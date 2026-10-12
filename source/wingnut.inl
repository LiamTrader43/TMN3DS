// Wingnut: a flying BossHenchman. It orbits its roaming area hovering, swipes with its tornado, dives across the screen
// from off it (a few times, from random directions), and flies to the right to fire waves of missiles across. Beaten,
// it goes down smoking. Included at the end of enemy.c (after boss.inl).

// Its FSM states (after BossHenchman's), its death's last state, its actions
enum { WINGNUT_DIVE_START = 28, WINGNUT_DIVE_WAIT, WINGNUT_DIVE_ATTACK, WINGNUT_DIVE_RETURN, WINGNUT_MISSILE_ATTACK };
#define WINGNUT_DEATH_GOING_DOWN 4
#define WINGNUT_ACTION_DIVE      4
#define WINGNUT_ACTION_MISSILE   5
// Wingnut.DiveDirection
enum { DIVE_LEFT, DIVE_RIGHT, DIVE_UP, DIVE_DOWN, DIVE_UP_LEFT, DIVE_UP_RIGHT, DIVE_DOWN_LEFT, DIVE_DOWN_RIGHT, DIVE_COUNT };
#define WINGNUT_MAX_MISSILES 160
#define WINGNUT_MAX_WAVES    16
typedef struct { float x, y; } DiveVec;

typedef struct WingnutState {
	float       orbitTimer, hoverTimer, roamBaseHeight;
	int         diveDirection, divePreviousDirection, diveAttackCounter;
	float       diveDelayTimer;
	bool        diveEnteredScreen;
	float       missileLaunchTimer;
	int         missileLaunchLoopCounter;
	bool        missileAttackLaunched;
	Projectile* missiles[WINGNUT_MAX_MISSILES]; // _missileActiveProjectiles
	int         missileCount;
	float       missileWaveTimer;
	int         missileWaveIndex;
	bool        hasPreviousMissileOffsetY;
	float       previousMissileOffsetY;
	int         previousMissileCounts[3], previousMissileCountCount;
	uint32_t    previousMissilePatterns[8];
	int         previousMissilePatternCount;
	struct { uint32_t pattern; float offsetY; } waves[WINGNUT_MAX_WAVES]; // _missileWaveEntries
	int         waveCount;
	// Its special effects' animator (the boss's blast FX one): where it's drawn and its flips
	float       fxPos[2];
	bool        fxFlipH, fxFlipV;
} WingnutState;

// Wingnut.PATTERNS_BY_MISSILE_COUNTS: which of the rows fire, by missile count
static const uint32_t kMissilePatterns[10][7] = {
	{ 1 }, { 3, 5 }, { 7, 21, 11, 13 }, { 15, 45, 27, 51, 85, 29, 23 }, { 31, 107, 93, 313, 341, 1317 },
	{ 63, 219, 119, 439, 1639, 1365, 4777 }, { 127, 443, 471, 223, 251 }, { 415, 487, 463, 499, 252, 127 },
	{ 999, 927, 1020, 1011, 831, 975 }, { 1999, 1279, 2041, 1855 },
};
static const int kMissilePatternCounts[10] = { 1, 2, 4, 7, 6, 7, 5, 6, 6, 4 };

static bool isWingnut(const Enemy* e) { return e->boss && F(e)->kind == ENEMY_WINGNUT; }
static WingnutState* W(Enemy* e) { return e->boss->wing; }

static void wingnutInit(Enemy* e) { e->boss->wing = calloc(1, sizeof(WingnutState)); }

static int diveAttackCountCurrent(const Enemy* e) { return isEnraged(e) ? BD(e)->diveAttackCountEnraged : BD(e)->diveAttackCountNormal; }
static int missileWaveCountCurrent(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->missileAttackWaveCountEnraged : BD(e)->missileAttackWaveCountNormal;
}

// Animator.CurrentAnimationID's setter (by name): the animation, unless it's already on
static void wingSetAnim(Enemy* e, const char* name) { animatorSetAnim(&e->c.anim, animFind(e->c.anim.set, name)); }
static void fxSetAnim(Enemy* e, const char* name)
{
	struct BossState* b = B(e);
	if (b->hasBlastFX)
		animatorSetAnim(&b->blastFX, animFind(b->blastFX.set, name));
}
static bool fxIs(const Enemy* e, const char* name)
{
	const struct BossState* b = e->boss;
	return b->hasBlastFX && b->blastFX.visible && !strcmp(animatorName(&b->blastFX), name);
}

// The FSM's named anchor on Wingnut's current frame, global (TryGetAnchorPointByName: zero when it has none)
static void wingAnchor(const Enemy* e, const char* name, float* x, float* y)
{
	const Character* c = &e->c;
	const AnimSet* set = c->anim.set;
	const TanmFrame* f = &set->frames[animatorFrame(&c->anim)];
	for (int i = 0; i < f->anchorCount; i++) {
		const TanmAnchor* a = &set->anchors[f->anchorFirst + i];
		if (!strcmp(animString(set, a->name), name)) {
			*x = c->obj.pos.x + (c->obj.flipped ? -a->x : a->x);
			*y = c->obj.pos.y - c->obj.pos.z + a->y;
			return;
		}
	}
	*x = *y = 0;
}

// Wingnut.GetOrbitPositionAtTime: a figure-of-eight over its roaming area
static void orbitPosition(Enemy* e, double t, float* x, float* y)
{
	const LvlBoss* d = BD(e);
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	Rect r = rectOffset(d->roamPacingArea, (int)cx, (int)cy);
	float vx = (float)(r.x + r.w / 2) + d->orbitOffset[0], vy = (float)(r.y + r.h / 2) + d->orbitOffset[1];
	float k = 2.0f / (3.0f - (float)cos(2.0 * t));
	*x = k * (float)sin(2.0 * t) / 2.0f * (float)r.w + vx;
	*y = k * (float)cos(t) * ((float)r.h / 2.0f) + vy;
}

// A move straight there this frame: the speed to cover it, reached at once (Vector3 / float: times 1 / it)
static void moveBy(Character* c, float dx, float dy, float dz, float dt)
{
	c->maxSpeed = (Vec3){ 0, 0, 0 };
	float inv = dt > 0 ? 1.0f / dt : 0;
	c->speed = dt > 0 ? (Vec3){ dx * inv, dy * inv, dz * inv } : (Vec3){ 0, 0, 0 };
	c->accel = dt > 0 ? (Vec3){ fabsf(dx) * inv, fabsf(dy) * inv, fabsf(dz) * inv } : (Vec3){ 0, 0, 0 };
}

static void updateOrbit(Enemy* e, float dt)
{
	WingnutState* w = W(e);
	w->orbitTimer += dt * BD(e)->orbitSpeed;
	float x, y;
	orbitPosition(e, (double)w->orbitTimer, &x, &y);
	Vec3 p = pos(e);
	moveBy(C(e), x - p.x, y - p.y, 0 - p.z, dt);
}

static void updateHoverHeight(Enemy* e, float dt)
{
	WingnutState* w = W(e);
	Character* c = C(e);
	if (!c->displacementEnabled)
		return;
	w->hoverTimer += dt;
	float n = w->roamBaseHeight + ((float)sin((double)(w->hoverTimer * BD(e)->hoverSpeed)) * 2.0f - 1.0f) * BD(e)->hoverIntensity -
	          c->obj.pos.z;
	c->maxSpeed.z = 0;
	c->speed.z = dt > 0 ? n / dt : 0;
	c->accel.z = dt > 0 ? fabsf(n) / dt : 0;
}

// Wingnut.Reset (after BossHenchman's): it flies, out of the playfield and past the camera's edges
static void wingnutReset(Enemy* e, Scene* s)
{
	(void)s;
	WingnutState* w = W(e);
	Character* c = C(e);
	charResetSpeed(c);
	c->collisionMask &= (uint16_t)~(COL_PLAYFIELD | COL_CAMERA);
	c->collideWithBoundaryX = false;
	c->collideWithBoundaryY = false;
	w->orbitTimer = 0;
	w->hoverTimer = 0;
	w->roamBaseHeight = c->obj.pos.z + BD(e)->hoverIntensity * 3.14159274f; // ((float)Math.PI)
	if (B(e)->hasBlastFX) {
		animatorReset(&B(e)->blastFX);
		animatorStop(&B(e)->blastFX);
	}
	w->diveDirection = DIVE_COUNT;
	w->divePreviousDirection = DIVE_COUNT;
	w->diveAttackCounter = 0;
	w->diveDelayTimer = 0;
	w->diveEnteredScreen = false;
	w->missileLaunchTimer = 0;
	w->missileLaunchLoopCounter = 0;
	w->missileAttackLaunched = false;
	w->missileCount = 0;
	w->missileWaveTimer = 0;
	w->missileWaveIndex = 0;
	w->hasPreviousMissileOffsetY = false;
	w->previousMissileCountCount = 0;
	w->previousMissilePatternCount = 0;
	w->waveCount = 0;
}

// Wingnut.SelectSpecial: a dive or the missiles (not three times running)
static void wingnutSelectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	double r = sceneRandomDouble(s, "Wingnut.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	b->specialCurrent = r < (double)k ? WINGNUT_ACTION_DIVE : WINGNUT_ACTION_MISSILE;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates) {
		b->specialCurrent = b->specialCurrent == WINGNUT_ACTION_MISSILE ? WINGNUT_ACTION_DIVE : WINGNUT_ACTION_MISSILE;
		b->specialRandomDuplicateCounter = 0;
	}
}

// Wingnut.GenerateMissileWave: a wave of missiles (how many, in which rows, how far off center), not like the last
// few
static void generateMissileWave(Enemy* e, Scene* s)
{
	WingnutState* w = W(e);
	const LvlBoss* d = BD(e);
	int count = 0, tries = 30;
	bool repeat;
	do {
		count = sceneRandomInt(s, "Wingnut.GenerateMissileWave", (int)d->missileAttackMissileCountPerWave.min,
		                       (int)d->missileAttackMissileCountPerWave.max); // (Range.GetRandomInt)
		tries--;
		repeat = false;
		for (int i = 0; i < w->previousMissileCountCount; i++)
			repeat |= w->previousMissileCounts[i] == count;
	} while (repeat && tries > 0);
	int row = count - 1 < 0 ? 0 : count - 1 > 9 ? 9 : count - 1;
	uint32_t pattern = 0;
	tries = 30;
	do {
		pattern = kMissilePatterns[row][sceneRandomInt(s, "Wingnut.GenerateMissileWave", 0, kMissilePatternCounts[row] - 1)];
		tries--;
		repeat = false;
		for (int i = 0; i < w->previousMissilePatternCount; i++)
			repeat |= w->previousMissilePatterns[i] == pattern;
	} while (repeat && tries > 0);
	float offset = 0;
	tries = 30;
	do {
		offset = (float)sceneRandomInt(s, "Wingnut.GenerateMissileWave", (int)d->missileAttackOffsetYRandom.min,
		                               (int)d->missileAttackOffsetYRandom.max);
		tries--;
	} while (w->hasPreviousMissileOffsetY && fabsf(offset - w->previousMissileOffsetY) < d->missileAttackOffsetYScatter &&
	         tries > 0);
	// (the offset isn't remembered: the game never sets _previousMissileOffsetY)
	if (w->previousMissileCountCount == 3) {
		memmove(&w->previousMissileCounts[0], &w->previousMissileCounts[1], 2 * sizeof(int));
		w->previousMissileCountCount--;
	}
	w->previousMissileCounts[w->previousMissileCountCount++] = count;
	if (w->previousMissilePatternCount == 8) {
		memmove(&w->previousMissilePatterns[0], &w->previousMissilePatterns[1], 7 * sizeof(uint32_t));
		w->previousMissilePatternCount--;
	}
	w->previousMissilePatterns[w->previousMissilePatternCount++] = pattern;
	if (w->waveCount < WINGNUT_MAX_WAVES) {
		w->waves[w->waveCount].pattern = pattern;
		w->waves[w->waveCount].offsetY = offset;
		w->waveCount++;
	}
}

// Wingnut.SpawnMissileWave: one missile per row its pattern has, from the screen's right edge, leftwards
static void spawnMissileWave(Enemy* e, Scene* s, uint32_t pattern, float offsetY)
{
	WingnutState* w = W(e);
	const LvlBoss* d = BD(e);
	int bits[32], n = 0, k = 0;
	uint32_t v = pattern;
	do { // (ExtractMissileBitIndexes)
		if ((v & 1) == 1)
			bits[n++] = k;
		k++;
		v >>= 1;
	} while (v != 0);
	float height = fabsf(d->attackPositionBottomRight[1] - d->attackPositionTopRight[1]);
	Rect z = sceneScreenZone(s);
	float right = (float)(z.x + z.w);
	float top = d->attackPositionTopRight[1] + height / 2.0f - (float)n / 2.0f * 24.0f;
	const AttackStats* pa = B(e)->laserFrenzyAttack;
	for (int i = 0; i < n; i++) {
		Vec3 p = { right + (float)(abs(i - n / 2) * 3), top + (float)(bits[i] * 24), d->missileAttackWaveHeight };
		p.y += offsetY;
		Projectile* pr = pa ? projectileSpawn(s, &e->c.obj, pa, p, (Vec3){ -1, 0, 0 }) : NULL;
		if (w->missileCount < WINGNUT_MAX_MISSILES)
			w->missiles[w->missileCount++] = pr;
	}
}

static bool shouldStopMissileAttack(Enemy* e)
{
	WingnutState* w = W(e);
	if (!w->missileAttackLaunched || w->missileWaveIndex < w->waveCount)
		return false;
	for (int i = 0; i < w->missileCount; i++)
		if (w->missiles[i] && w->missiles[i]->c.obj.visibleOnScreen)
			return false;
	return true;
}

// Wingnut.StartAction: a dive, the missiles (their waves drawn up first), or BossHenchman's
static bool wingnutStartAction(Enemy* e, Scene* s, uint8_t action)
{
	if (action != WINGNUT_ACTION_DIVE && action != WINGNUT_ACTION_MISSILE)
		return false;
	enemyReleaseCurrentSlot(e, s);
	if (action == WINGNUT_ACTION_DIVE) {
		changeState(e, s, WINGNUT_DIVE_START);
	} else {
		bossUpdateTarget(e, s);
		W(e)->waveCount = 0; // (GenerateMissileWaves)
		for (int i = 0; i < missileWaveCountCurrent(e); i++)
			generateMissileWave(e, s);
		changeState(e, s, WINGNUT_MISSILE_ATTACK);
	}
	return true;
}

// Wingnut.IsTargetInAttackRange: its attack's reach, around it and a little more
static bool wingnutTargetInAttackRange(Enemy* e, float rx, float ry)
{
	if (!e->target)
		return false;
	Rect r = rectOffset(e->currentAttackReach, (int)pos(e).x, (int)pos(e).y);
	r = (Rect){ r.x - 32, r.y - 32, r.w + 64, r.h + 64 };
	return rectContainsPoint(r, rx, ry);
}

static DiveVec diveVector(int dir)
{
	switch (dir) {
	case DIVE_RIGHT:      return (DiveVec){ 1, 0 };
	case DIVE_UP:         return (DiveVec){ 0, -1 };
	case DIVE_DOWN:       return (DiveVec){ 0, 1 };
	case DIVE_UP_LEFT:    return (DiveVec){ -1, -1 };
	case DIVE_UP_RIGHT:   return (DiveVec){ 1, -1 };
	case DIVE_DOWN_LEFT:  return (DiveVec){ -1, 1 };
	case DIVE_DOWN_RIGHT: return (DiveVec){ 1, 1 };
	default:              return (DiveVec){ -1, 0 };
	}
}

static const char* diveAnim(int dir)
{
	switch (dir) {
	case DIVE_LEFT: case DIVE_RIGHT:          return "Divehorizontal";
	case DIVE_UP:                             return "Diveverticalup";
	case DIVE_DOWN:                           return "Diveverticaldown";
	case DIVE_UP_LEFT: case DIVE_UP_RIGHT:    return "Divediagonalascending";
	case DIVE_DOWN_LEFT: case DIVE_DOWN_RIGHT: return "Divediagonaldescending";
	default:                                  return "";
	}
}

static const char* diveFXAnim(int dir)
{
	switch (dir) {
	case DIVE_LEFT: case DIVE_RIGHT: return "Trailhorizontal";
	case DIVE_UP: case DIVE_DOWN:    return "Trailvertical";
	case DIVE_COUNT:                 return "";
	default:                         return "Traildiagonal";
	}
}

// Wingnut.GetAttackAnimations: its dive, looping the direction's animation
static bool wingnutAttackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                                   const char** recovery)
{
	const Enemy* e = (const Enemy*)c;
	if (!isWingnut(e) || a != e->boss->blastAttack)
		return false;
	*anim = "";
	*loop = diveAnim(e->boss->wing->diveDirection);
	*recovery = "";
	return true;
}

// Wingnut.Get3DAttackBoxDepth: a vertical dive reaches its own depth range
static bool wingnutAttackBoxDepth(const Character* c, int i, Range* out)
{
	(void)i;
	const Enemy* e = (const Enemy*)c;
	if (!isWingnut(e) || c->currentAttack != e->boss->blastAttack)
		return false;
	int dir = e->boss->wing->diveDirection;
	if (dir != DIVE_UP && dir != DIVE_DOWN)
		return false;
	*out = rangeOffset(BD(e)->diveVerticalAttackDepth, c->obj.pos.y);
	return true;
}

// Wingnut.GetVisibilityZone: its effect's frame too, while it shows
static Rect wingnutVisibilityZone(const Character* c, Rect r)
{
	const Enemy* e = (const Enemy*)c;
	const struct BossState* b = e->boss;
	if (!b->hasBlastFX || !b->blastFX.visible)
		return r;
	const WingnutState* w = b->wing;
	const TanmFrame* f = &b->blastFX.set->frames[animatorFrame(&b->blastFX)];
	Rect fr = { f->rectX, f->rectY, f->rectW, f->rectH };
	if (fr.w > 0) { // (TransformBox)
		if (w->fxFlipH)
			fr.x = -fr.w - fr.x;
		if (w->fxFlipV)
			fr.y = -fr.h - fr.y;
		fr.x += (int)w->fxPos[0];
		fr.y += (int)w->fxPos[1];
	}
	return rectUnion(r, fr);
}

static void wingFXAtDiveAnchor(Enemy* e)
{
	WingnutState* w = W(e);
	wingAnchor(e, "FXAnchor", &w->fxPos[0], &w->fxPos[1]);
}

static void wingnutStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		play(e, F(e)->walkAnim);
		charSetFlipped(c, !c->faceRightOnStart);
		break;
	case STEP_TICK: {
		float x, y;
		orbitPosition(e, (double)W(e)->orbitTimer, &x, &y);
		Vec3 p = pos(e);
		if (dist2(x, y, p.x, p.y) > 25) { // (back toward its orbit first, a pixel a frame)
			float dx = x - p.x, dy = y - p.y;
			float d2 = dx * dx + dy * dy;
			float inv = d2 != 0 ? 1.0f / (float)sqrt((double)d2) : 0; // (NormalizedOrZero)
			moveBy(c, dx * inv, dy * inv, 0, dt);
		} else {
			updateOrbit(e, dt);
		}
		updateHoverHeight(e, dt);
		if (b->roamer.attackReady && e->target && e->slot) {
			Vec3 v = slotPosition(e->slot, s, e);
			if (wingnutTargetInAttackRange(e, v.x, v.y)) {
				changeState(e, s, HENCH_STANDARD_ATTACK);
				break;
			}
		}
		if (isRoamTimedOut(e) && b->currentPattern == PATTERN_ROAM)
			changePattern(e, PATTERN_SPECIAL_ATTACK);
		if (bossTryStartAttack(e))
			bossSelectAttack(e, s);
		break;
	}
	}
}

static void wingnutStateDiveAttack(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	WingnutState* w = W(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->canBeMovedByClientAttack = false;
		c->hasArmor = true;
		charResetSpeed(c);
		c->collisionMask = COL_PLAYER;
		w->diveEnteredScreen = false;
		c->currentAttack = b->blastAttack;
		// (a direction across from the last one, on both axes)
		for (int n = 100; n > 0; n--) {
			w->diveDirection = sceneRandomInt(s, "Wingnut.StateDiveAttack", 0, 7);
			if (w->divePreviousDirection == DIVE_COUNT)
				break;
			DiveVec v = diveVector(w->diveDirection), pv = diveVector(w->divePreviousDirection);
			if (signf(pv.x) != signf(v.x) && signf(pv.y) != signf(v.y))
				break;
		}
		Player* list[SCENE_MAX_PLAYERS];
		int nl = 0;
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = s->players[i];
			if (p && p->c.obj.active && !p->c.cvt->isInStateKO(&p->c)) // (!IsKO)
				list[nl++] = p;
		}
		if (nl > 0)
			setTarget(e, s, list[sceneRandomInt(s, "Wingnut.StateDiveAttack", 0, nl - 1)]);
		DiveVec v = diveVector(w->diveDirection);
		float len2 = v.x * v.x + v.y * v.y;
		float inv = len2 != 0 ? 1.0f / (float)sqrt((double)len2) : 0; // (NormalizedOrZero)
		v = (DiveVec){ v.x * inv, v.y * inv };
		const LvlBoss* d = BD(e);
		Vec3 from;
		if (e->target) {
			from = e->target->c.obj.pos;
		} else {
			float cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
			float rx = sceneRandomFloat(s, "Wingnut.StateDiveAttack", -64, 64);
			float ry = sceneRandomFloat(s, "Wingnut.StateDiveAttack", -32, 32);
			from = (Vec3){ cx + rx, cy + ry, d->diveAttackHeightZ };
		}
		c->obj.pos = (Vec3){ from.x - (float)CAMERA_FRAME_W * v.x, from.y - (float)CAMERA_FRAME_W * v.y, d->diveAttackHeightZ };
		c->accel = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ d->diveAttackSpeed * v.x, d->diveAttackSpeed * v.y, 0 };
		c->speed = c->maxSpeed;
		charSetFlipped(c, v.x == 0 ? !c->obj.flipped : v.x < 0);
		fxSetAnim(e, diveFXAnim(w->diveDirection));
		w->fxFlipH = v.x < 0;
		w->fxFlipV = v.y > 0;
		if (b->hasBlastFX)
			animatorReplay(&b->blastFX);
		w->diveAttackCounter++;
		c->localTimer = 0;
		break;
	}
	case STEP_TICK:
		scenePlaySound(s, BD(e)->diveAttackSoundLoop);
		c->localTimer += dt;
		if (c->localTimer >= 3)
			w->diveEnteredScreen = true;
		wingFXAtDiveAnchor(e);
		if (isFullyOnScreen(e, s)) {
			w->diveEnteredScreen = true;
		} else if (!c->obj.visibleOnScreen && w->diveEnteredScreen) {
			if (w->diveAttackCounter < diveAttackCountCurrent(e)) {
				w->diveDelayTimer = BD(e)->diveRepeatDelay * (isEnraged(e) ? BD(e)->diveDelayEnragedFactor : 1.0f);
				changeState(e, s, WINGNUT_DIVE_WAIT);
			} else {
				changeState(e, s, WINGNUT_DIVE_RETURN);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		w->divePreviousDirection = w->diveDirection;
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		w->fxFlipV = false;
		c->hasArmor = false;
		c->canBeMovedByClientAttack = true;
		break;
	}
	baseStateAttack(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR)
		wingFXAtDiveAnchor(e);
}

static void wingnutStateMissileAttack(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	WingnutState* w = W(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		w->missileLaunchTimer = 0;
		w->missileLaunchLoopCounter = 0;
		w->missileAttackLaunched = false;
		w->missileWaveTimer = d->missileAttackInitialDelay;
		w->missileWaveIndex = 0;
		c->accel = (Vec3){ d->missileAttackBossFlyAccelX, d->missileAttackBossDriftAccelY, 0 };
		c->maxSpeed = (Vec3){ 0, sceneRandomDouble(s, "Wingnut.StateMissileAttack") < 0.5 ? -d->missileAttackBossDriftSpeedY
		                                                                                     : d->missileAttackBossDriftSpeedY, 0 };
		if (c->obj.pos.x != d->missileAttackPositionX)
			c->maxSpeed.x = d->missileAttackPositionX < c->obj.pos.x ? -d->missileAttackBossFlySpeedX : d->missileAttackBossFlySpeedX;
		c->speed = (Vec3){ 0, 0, 0 };
		wingSetAnim(e, "Missileattackantic");
		break;
	case STEP_TICK:
		if ((c->maxSpeed.x < 0 && c->obj.pos.x <= d->missileAttackPositionX) ||
		    (c->maxSpeed.x > 0 && c->obj.pos.x >= d->missileAttackPositionX)) {
			c->obj.pos.x = d->missileAttackPositionX;
			c->speed.x = 0;
			c->maxSpeed.x = 0;
		}
		if ((c->maxSpeed.y < 0 && c->obj.pos.y <= d->attackPositionTopRight[1] + d->missileAttackBossDriftBorderY) ||
		    (c->maxSpeed.y > 0 && c->obj.pos.y >= d->attackPositionBottomRight[1] - d->missileAttackBossDriftBorderY))
			c->maxSpeed = (Vec3){ c->maxSpeed.x * 1.0f, c->maxSpeed.y * -1.0f, c->maxSpeed.z * 1.0f };
		updateHoverHeight(e, dt);
		w->fxFlipH = c->obj.flipped;
		w->fxPos[0] = c->obj.pos.x;
		w->fxPos[1] = c->obj.pos.y - c->obj.pos.z;
		if (b->hasBlastFX && b->blastFX.visible && b->blastFX.finished) {
			if (fxIs(e, "Misslevolleystart"))
				fxSetAnim(e, "Misslevolleyloop");
			else if (fxIs(e, "Misslevolleyloop") && w->missileLaunchLoopCounter >= d->missileLaunchLoopCount)
				fxSetAnim(e, "Misslevolleyend");
			else if (fxIs(e, "Misslevolleyend"))
				animatorStop(&b->blastFX);
		}
		if (animIs(e, "Missileattackloop") && fabsf(c->obj.pos.x - d->missileAttackPositionX) < 3) {
			w->missileLaunchTimer += dt;
			if (!w->missileAttackLaunched && w->missileLaunchTimer > d->missileLaunchDelay) {
				fxSetAnim(e, "Misslevolleystart");
				wingSetAnim(e, "Missileattackshoot");
				w->missileAttackLaunched = true;
			}
		} else if (c->anim.finished) {
			if (animIs(e, "Missileattackantic")) {
				wingSetAnim(e, "Missileattackloop");
			} else if (animIs(e, "Missileattackshoot")) {
				w->missileLaunchLoopCounter++;
				if (w->missileLaunchLoopCounter >= d->missileLaunchLoopCount)
					wingSetAnim(e, "Missileattackloop");
			} else if (animIs(e, "Missileattackend")) {
				changeState(e, s, ENEMY_IDLE);
				break;
			}
		}
		if (w->missileAttackLaunched) {
			w->missileWaveTimer -= dt;
			if (w->missileWaveTimer < 0 && w->missileWaveIndex < w->waveCount) {
				spawnMissileWave(e, s, w->waves[w->missileWaveIndex].pattern, w->waves[w->missileWaveIndex].offsetY);
				w->missileWaveIndex++;
				w->missileWaveTimer += d->missileAttackRepeatDelay;
			}
		}
		if (shouldStopMissileAttack(e))
			wingSetAnim(e, "Missileattackend");
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		stopAction(e, s);
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		w->missileCount = 0;
		break;
	}
}

static bool wingnutRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	WingnutState* w = W(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (st) {
	case HENCH_ROAMING:
		wingnutStateRoaming(e, s, step, dt);
		return true;
	case ENEMY_HURT:
		stateHurt(e, s, step, dt); // (Enemy's; no turning to the hitter: FaceInstigatorOnHit)
		if (step == STEP_CONSTRUCTOR)
			charResetSpeed(c);
		return true;
	case HENCH_STANDARD_ATTACK:
		henchStateStandardAttack(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) { // (its tornado lasts its loop's animation once)
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = animDurationByName(e, B(e)->standardAttack->animLoop);
		}
		return true;
	case WINGNUT_DIVE_START:
		if (step == STEP_CONSTRUCTOR) {
			c->hasArmor = true;
			wingSetAnim(e, "Diveantic");
			w->diveAttackCounter = 0;
			c->accel = (Vec3){ 0, 0, d->diveStartAccel };
			c->maxSpeed = (Vec3){ 0, 0, d->diveStartSpeed };
		} else if (step == STEP_TICK) {
			if (animIs(e, "Diveantic") && c->anim.finished)
				wingSetAnim(e, "Diveantichold");
			if (!c->obj.visibleOnScreen) {
				w->diveDelayTimer = d->diveInitialDelay * (isEnraged(e) ? d->diveDelayEnragedFactor : 1.0f);
				changeState(e, s, WINGNUT_DIVE_WAIT);
			}
		} else if (step == STEP_DESTRUCTOR) {
			c->hasArmor = false;
		}
		return true;
	case WINGNUT_DIVE_WAIT:
		if (step == STEP_CONSTRUCTOR) {
			c->accel = (Vec3){ 0, 0, d->diveStartAccel };
			c->maxSpeed = (Vec3){ 0, 0, d->diveStartSpeed };
			c->hasArmor = true;
		} else if (step == STEP_TICK) {
			w->diveDelayTimer -= dt;
			if (w->diveDelayTimer <= 0)
				changeState(e, s, WINGNUT_DIVE_ATTACK);
		} else if (step == STEP_DESTRUCTOR) {
			c->hasArmor = false;
		}
		return true;
	case WINGNUT_DIVE_ATTACK:
		wingnutStateDiveAttack(e, s, step, dt);
		return true;
	case WINGNUT_DIVE_RETURN:
		if (step == STEP_CONSTRUCTOR) {
			c->hasArmor = true;
			wingSetAnim(e, "Diverecovery");
			float x, y;
			orbitPosition(e, (double)w->orbitTimer, &x, &y);
			c->obj.pos = (Vec3){ x, y, 300 };
			c->speed = (Vec3){ 0, 0, 0 };
			c->accel = (Vec3){ 0, 0, d->diveReturnAccel };
			c->maxSpeed = (Vec3){ 0, 0, -d->diveReturnSpeed };
			charSetFlipped(c, !c->faceRightOnStart);
		} else if (step == STEP_TICK) {
			if (c->obj.pos.z < c->obj.initialPos.z) {
				changeState(e, s, ENEMY_IDLE);
				c->obj.pos.z = c->obj.initialPos.z;
			}
		} else if (step == STEP_DESTRUCTOR) {
			charResetSpeed(c);
			c->hasArmor = false;
			stopAction(e, s);
		}
		return true;
	case WINGNUT_MISSILE_ATTACK:
		wingnutStateMissileAttack(e, s, step, dt);
		return true;
	}
	return false;
}

// Wingnut.BossDeathStateStaggering (its own) and BossDeathStateGoingDown: shaking where it was hit, a hop up and down
// to where it flew, then away smoking
static bool wingnutDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	WingnutState* w = W(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (st) {
	case BOSS_DEATH_STAGGERING:
		switch (step) {
		case STEP_CONSTRUCTOR:
			charResetSpeed(c);
			c->collisionMask &= (uint16_t)~COL_CAMERA;
			play(e, F(e)->hitstunAnim);
			scenePlaySound(s, d->bossDeathStaggerStartSound);
			charStartShake(c, d->bossDeathShakeDuration, d->bossDeathShakeFrequency, d->bossDeathShakeAmplitude);
			b->deathShakeTimer = d->bossDeathShakeDuration;
			charStopBodyAttack(c);
			break;
		case STEP_TICK:
			if (c->speed.z < 0 && c->obj.pos.z < c->obj.initialPos.z) {
				c->obj.pos.z = c->obj.initialPos.z;
				charResetSpeed(c);
			}
			b->deathShakeTimer -= dt;
			if (b->deathShakeTimer <= 0 && !animIs(e, F(e)->koAnim)) {
				c->speed = (Vec3){ 0, 0, 120 };
				c->accel = (Vec3){ 0, 0, c->cls->jumpGravityAcceleration };
				c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
				play(e, F(e)->koAnim);
			} else if (animIs(e, F(e)->koAnim) && c->obj.pos.z == c->obj.initialPos.z) {
				bossDeathChangeState(e, s, WINGNUT_DEATH_GOING_DOWN);
			}
			break;
		case STEP_DESTRUCTOR:
			charStopShake(c);
			break;
		}
		return true;
	case WINGNUT_DEATH_GOING_DOWN: {
		float h = c->obj.flipped ? 1.0f : -1.0f; // (InvertFacing(!IsFacingRight): x turned round when it faces right)
		switch (step) {
		case STEP_CONSTRUCTOR:
			fxSetAnim(e, "Kosmokeintro");
			w->fxFlipH = c->obj.flipped;
			w->fxPos[0] = c->obj.pos.x;
			w->fxPos[1] = c->obj.pos.y - c->obj.pos.z;
			if (b->hasBlastFX)
				animatorReplay(&b->blastFX);
			c->speed = (Vec3){ 50.0f * h, 0, 100 };
			c->accel = (Vec3){ 60, 0, c->cls->gravityAcceleration };
			c->maxSpeed = (Vec3){ 10.0f * h, 0, c->cls->gravityMaxSpeed };
			break;
		case STEP_TICK:
			w->fxFlipH = c->obj.flipped;
			w->fxPos[0] = c->obj.pos.x;
			w->fxPos[1] = c->obj.pos.y - c->obj.pos.z;
			if (fxIs(e, "Kosmokeintro") && b->blastFX.finished)
				fxSetAnim(e, "Kosmokeloop");
			if (!c->obj.visibleOnScreen) {
				sceneCameraShake(s, 5, 5, 1);
				bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
			}
			break;
		case STEP_DESTRUCTOR:
			if (b->hasBlastFX)
				animatorStop(&b->blastFX);
			c->hasArmor = false;
			break;
		}
		return true;
	}
	}
	return false;
}

// Wingnut.Tick (after BossHenchman's): its effect animates while it shows
static void wingnutTick(Enemy* e, float dt)
{
	struct BossState* b = B(e);
	if (b->hasBlastFX && b->blastFX.visible)
		animatorTick(&b->blastFX, dt);
}

bool enemyBossOverlayPlacement(const Enemy* e, float* x, float* y, bool* flipX, bool* flipY)
{
	if (e->boss && e->boss->bx) { // (Baxter's shield: Character's overlay, where his animation is)
		const Character* c = &e->c;
		*x = c->obj.pos.x + c->animOffset.x;
		*y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
		*flipX = c->obj.flipped;
		*flipY = false;
		return true;
	}
	if (!e->boss || !e->boss->wing)
		return false;
	const WingnutState* w = e->boss->wing;
	*x = w->fxPos[0];
	*y = w->fxPos[1];
	*flipX = w->fxFlipH;
	*flipY = w->fxFlipV;
	return true;
}
