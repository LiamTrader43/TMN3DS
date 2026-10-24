// Zorax: the eleventh stage's boss (a BossHenchman). It punches, keeps an EnforcerShield up in front (triceraton.inl;
// broken, a new one comes later, and its next special is a stampede), turns slowly to keep it toward its target and
// pokes a player jumping into its horns. Its special is a laser blast (a few shots in eight directions, the first at
// its target); its super special a stampede (Triceratons charging across the screen, a couple of them staying to
// fight). Hit too much too fast, it hops away and does one or the other. Included at the end of enemy.c (after
// triceraton.inl).

enum { ZX_LASER_BLAST_ANTIC = 28, ZX_LASER_BLAST_SHOOT, ZX_LASER_BLAST_RECOVERY, ZX_STAMPEDE, ZX_SPAWN_SHIELD,
       ZX_POKE_ATTACK, ZX_WAIT_TO_TURN };
enum { ZX_ACTION_LASER_BLAST = 4, ZX_ACTION_STAMPEDE = 5, ZX_ACTION_SAFETY = 6 };
enum { LB_RIGHT, LB_DOWN_RIGHT, LB_UP_RIGHT, LB_LEFT, LB_DOWN_LEFT, LB_UP_LEFT, LB_COUNT };

#define ZX_MAX_STAMPEDE 32

typedef struct ZoraxState {
	int   laserBlastShotDirection, laserBlastCurrentIndex;
	int   laserBlastChoices[SCENE_MAX_PLAYERS + LB_COUNT], laserBlastChoiceCount;
	int   laserBlastHistory[LB_COUNT], laserBlastHistoryCount;
	bool  laserBlastInterruptedByGrudge;
	bool  canSpawnShield, hasShieldBreakReaction;
	float shieldRespawnTimer;
	bool  stampedeActive;
	bool  stampedeFlags[ZX_MAX_STAMPEDE];
	int   stampedeFlagCount, stampedeSpawnIndex;
	float stampedeSpawnTimer, stampedeDirection, stampedeShakeIntervalTimer, stampedeShakeHoldTimer, lastStampedeTimer;
	float safetyDetectionTimer, safetyCooldownTimer;
	int   safetyHitCount;
	bool  safetyReactionActive;
} ZoraxState;

static bool isZorax(const Enemy* e) { return e->boss && e->boss->zx; }
static ZoraxState* ZX(Enemy* e) { return e->boss->zx; }

static void zoraxInit(Enemy* e)
{
	e->boss->zx = calloc(1, sizeof(ZoraxState));
	if (e->shield) {
		const LvlBoss* d = BD(e);
		e->shield->offset = (Vec3){ d->shieldOffset[0], d->shieldOffset[1], d->shieldOffset[2] };
	}
}

static bool zxSafetyReactionAvailable(const Enemy* e)
{
	const ZoraxState* z = e->boss->zx;
	return !z->safetyReactionActive && z->safetyHitCount >= BD(e)->safetyDetectionHitCount && z->safetyDetectionTimer > 0 &&
	       z->safetyCooldownTimer <= 0;
}

// Zorax.CanFaceTarget: with its shield up, only a target on the ground
static bool zxCanFaceTarget(const Enemy* e)
{
	return e->target && (!shieldActive(e->shield) || charIsOnGround(&e->target->c));
}

// (StateIdle, StateRoaming, TryTurnToFace with the shield up: facing away from its target, it waits, then turns)
static bool zxShouldWaitToTurn(const Enemy* e)
{
	return zxCanFaceTarget(e) && fabsf(e->target->c.obj.pos.x - e->c.obj.pos.x) >= 8 &&
	       (e->target->c.obj.pos.x < e->c.obj.pos.x) != e->c.obj.flipped;
}

static void zoraxReset(Enemy* e)
{
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	memset(z, 0, sizeof(*z));
	z->laserBlastShotDirection = LB_COUNT;
	if (e->shield)
		shieldReset(e->shield);
	z->shieldRespawnTimer = BD(e)->shieldRespawnInitial;
	z->lastStampedeTimer = -1;
	// SetupHornsAlwaysHurt
	c->currentPokeTriggerDamage = damageInfoGenerate(e->specialAttack4, &c->obj);
	c->currentPokeAttackDamage = damageInfoGenerate(e->specialAttack3, &c->obj);
}

// Zorax.ProcessAttackResult (after the rest): hits taken toward its safety reaction
static void zoraxAfterProcessAttackResult(Enemy* e, const AttackResult* r)
{
	if (attackResultDidDamage(r)) {
		ZX(e)->safetyHitCount++;
		ZX(e)->safetyDetectionTimer = BD(e)->safetyDetectionDuration;
	}
}

bool enemyIsShieldActive(const Enemy* e) { return (isZorax(e) || isEnforcer(e)) && shieldActive(e->shield); }

// Zorax.OnAttackBlock (after Character's): its shield takes the blow; broken, a new one later
static void zoraxOnAttackBlock(Enemy* e, Scene* s, const AttackResult* r)
{
	if (e->shield && shieldHurt(e->shield, &r->damage)) {
		Range d = BD(e)->shieldRespawnDuration;
		ZX(e)->shieldRespawnTimer = sceneRandomFloat(s, "Zorax.OnAttackBlock", d.min, d.max);
	}
}

static void zxSpawnTriceraton(Enemy* e, Scene* s, Vec3 at, bool flipped, bool isActiveEncounter)
{
	struct BossState* b = B(e);
	SceneObject* o = sceneSpawnPooled(s, BD(e)->stampedePool, at);
	if (!o || o->kind != OBJ_ENEMY)
		return;
	Enemy* t = (Enemy*)o;
	t->c.collideWithBoundaryX = false;
	t->creator = e;
	charSetFlipped(&t->c, flipped);
	enemyTriceratonStampedeCharge(t, s, isActiveEncounter);
	if (isActiveEncounter && b->activeSummonCount < BOSS_MAX_SUMMONS)
		b->activeSummons[b->activeSummonCount++] = o;
	ZX(e)->stampedeShakeHoldTimer = 1.25f;
}

static void zxStartStampede(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	const LvlBoss* d = BD(e);
	if (z->stampedeActive)
		return;
	int count = sceneRandomInt(s, "Zorax.StartStampede", (int)d->stampedeSpawnCount.min, (int)d->stampedeSpawnCount.max);
	int active = sceneRandomInt(s, "Zorax.StartStampede", (int)d->stampedeActiveEncounterCount.min,
	                            (int)d->stampedeActiveEncounterCount.max);
	if (count > ZX_MAX_STAMPEDE)
		count = ZX_MAX_STAMPEDE;
	if (active > count)
		active = count;
	z->stampedeFlagCount = count;
	for (int i = 0; i < count; i++)
		z->stampedeFlags[i] = i < active;
	for (int n = count - 1; n > 0; n--) { // (Shuffle)
		int k = sceneRandomInt(s, "Helpers.Shuffle", 0, n);
		bool v = z->stampedeFlags[k];
		z->stampedeFlags[k] = z->stampedeFlags[n];
		z->stampedeFlags[n] = v;
	}
	z->stampedeActive = true;
	z->stampedeSpawnIndex = 0;
	z->stampedeSpawnTimer = 0;
	z->stampedeDirection = -(float)charHValue(&e->c);
	z->lastStampedeTimer = -1;
}

static void zxUpdateStampede(Enemy* e, Scene* s, float dt)
{
	ZoraxState* z = ZX(e);
	const LvlBoss* d = BD(e);
	struct BossState* b = B(e);
	if (!z->stampedeActive)
		return;
	z->stampedeSpawnTimer -= dt;
	if (!(z->stampedeSpawnTimer <= 0) || z->stampedeSpawnIndex >= z->stampedeFlagCount)
		return;
	Player* targets[SCENE_MAX_PLAYERS];
	int n = 0;
	for (int i = 0; i < s->playerCount; i++)
		if (s->players[i] && s->players[i]->c.obj.active && !charIsDead(&s->players[i]->c))
			targets[n++] = s->players[i];
	float top = fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]);
	float bottom = fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]);
	float x = (s->camera->x + CAMERA_FRAME_W / 2.0f) + z->stampedeDirection * (float)CAMERA_FRAME_W; // (CenterPos, GameResolution)
	float y;
	if (z->stampedeSpawnIndex % 3 == 0 && n > 0) {
		Player* p = targets[sceneRandomInt(s, "Zorax.UpdateStampede", 0, n - 1)];
		y = parisClamp(p->c.obj.pos.y + (float)sceneRandomInt(s, "Zorax.UpdateStampede", -16, 16), top, bottom);
	} else {
		y = sceneRandomFloat(s, "Zorax.UpdateStampede", top, bottom);
	}
	bool isActiveEncounter = b->activeSummonCount < d->summonMaxCount && z->stampedeFlags[z->stampedeSpawnIndex];
	zxSpawnTriceraton(e, s, (Vec3){ x, y, pos(e).z }, z->stampedeDirection > 0, isActiveEncounter);
	z->stampedeSpawnIndex++;
	if (z->stampedeSpawnIndex < z->stampedeFlagCount) {
		z->stampedeSpawnTimer = isEnraged(e) ? d->stampedeSpawnDelayEnraged : d->stampedeSpawnDelayNormal;
		return;
	}
	z->stampedeActive = false;
	z->lastStampedeTimer = 0;
}

void zxStartStampedeEvent(Enemy* e, Scene* s)
{
	if (!ZX(e)->stampedeActive)
		zxStartStampede(e, s);
}

// Zorax.Tick (after BossHenchman's)
static void zoraxTick(Enemy* e, Scene* s, float dt)
{
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	z->safetyCooldownTimer -= dt;
	if (z->safetyDetectionTimer > 0) {
		z->safetyDetectionTimer -= dt;
		if (z->safetyDetectionTimer <= 0)
			z->safetyHitCount = 0;
	}
	shieldTick(e, dt);
	if (charIsDead(c) && shieldActive(e->shield) && !shieldIsDead(e->shield))
		shieldDestroy(e->shield);
	if (c->state != BOSS_INTRO && !shieldActive(e->shield)) {
		z->shieldRespawnTimer -= dt;
		if (z->shieldRespawnTimer <= 0)
			z->canSpawnShield = true;
	}
	if (z->stampedeShakeHoldTimer > 0) {
		z->stampedeShakeHoldTimer -= dt;
		z->stampedeShakeIntervalTimer -= dt;
		if (z->stampedeShakeIntervalTimer <= 0) {
			sceneCameraShake(s, 3, 3, 0.08f);
			z->stampedeShakeIntervalTimer = 0.08f;
		}
	}
	zxUpdateStampede(e, s, dt);
	if (z->lastStampedeTimer >= 0)
		z->lastStampedeTimer += dt;
}

// Zorax.CleanupSpawnedObjects is after Boss's (cleanupSpawnedObjects calls it)

// Zorax.SelectSpecial: its stampede after its shield broke (unless one's running), else the laser blast
static void zoraxSelectSpecial(Enemy* e)
{
	ZoraxState* z = ZX(e);
	if (z->hasShieldBreakReaction && !z->stampedeActive) {
		z->hasShieldBreakReaction = false;
		B(e)->specialCurrent = ZX_ACTION_STAMPEDE;
	} else {
		B(e)->specialCurrent = ZX_ACTION_LASER_BLAST;
	}
}

// Zorax.StartSuperSpecial: the stampede, unless one's running or the last was too recent
static void zoraxStartSuperSpecial(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	if (!z->stampedeActive && (z->lastStampedeTimer < 0 || z->lastStampedeTimer > BD(e)->stampedeDelay[s->difficulty]))
		startAction(e, s, ZX_ACTION_STAMPEDE);
	else
		startAction(e, s, ZX_ACTION_LASER_BLAST);
}

// Zorax.TryStartAttack (before BossHenchman's: true already)
static bool zoraxTryStartAttackFirst(const Enemy* e)
{
	const ZoraxState* z = e->boss->zx;
	if (e->boss->currentPattern == PATTERN_ROAM)
		return !e->boss->roamer.attackReady && (z->canSpawnShield || z->hasShieldBreakReaction || zxSafetyReactionAvailable(e));
	return zxSafetyReactionAvailable(e);
}

// Zorax.SelectAttack (before BossHenchman's; true: handled)
static bool zoraxSelectAttack(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	if (!canDoBehavior(e))
		return true;
	if (B(e)->currentPattern != PATTERN_ROAM)
		return false;
	if (zxSafetyReactionAvailable(e) &&
	    ((!isGrudgeReactionAvailable(e) && !isProximityReactionAvailable(e)) ||
	     sceneRandomDouble(s, "Zorax.SelectAttack") < (double)BD(e)->safetyVsGrudgePriorityChance)) {
		startAction(e, s, ZX_ACTION_SAFETY);
		return true;
	}
	if (z->hasShieldBreakReaction && !z->stampedeActive) {
		changePattern(e, PATTERN_SPECIAL_ATTACK);
		startSpecial(e, s);
		return true;
	}
	if (z->canSpawnShield) {
		changeState(e, s, ZX_SPAWN_SHIELD);
		return true;
	}
	return false;
}

// Zorax.StartAction (true: its own)
static bool zoraxStartAction(Enemy* e, Scene* s, uint8_t action)
{
	if (action != ZX_ACTION_SAFETY && action != ZX_ACTION_LASER_BLAST && action != ZX_ACTION_STAMPEDE)
		return false;
	enemyReleaseCurrentSlot(e, s);
	if (action == ZX_ACTION_SAFETY) {
		float x, y;
		chargeAttackPosition(e, true, &x, &y);
		startHop2D(e, s, ZX_ACTION_SAFETY, x, y);
	} else {
		changeState(e, s, action == ZX_ACTION_LASER_BLAST ? ZX_LASER_BLAST_ANTIC : ZX_STAMPEDE);
	}
	return true;
}

// Zorax.StartSafetyReaction (from its hop's end): facing the arena's middle, a stampede or a special
static void zxStartSafetyReaction(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	charSetFlipped(&e->c, cx < pos(e).x);
	z->safetyReactionActive = true;
	if (!z->stampedeActive && sceneRandomDouble(s, "Zorax.StartSafetyReaction") < (double)BD(e)->safetyStampedeChance) {
		changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
		startSuperSpecial(e, s);
	} else {
		changePattern(e, PATTERN_SPECIAL_ATTACK);
		startSpecial(e, s);
	}
}

// Zorax.StopAction (true: handled, BossHenchman's not to follow)
static bool zoraxStopAction(Enemy* e)
{
	ZoraxState* z = ZX(e);
	if (z->canSpawnShield) {
		z->canSpawnShield = false;
		z->shieldRespawnTimer = 0.3f;
	}
	if (z->laserBlastInterruptedByGrudge)
		return true;
	if (z->safetyReactionActive) { // (DoneSafetyReaction)
		z->safetyHitCount = 0;
		z->safetyDetectionTimer = 0;
		z->safetyCooldownTimer = BD(e)->safetyCooldownDuration;
		z->safetyReactionActive = false;
		return true;
	}
	return false;
}

static int zxShotCount(const Enemy* e) { return isEnraged(e) ? BD(e)->laserBlastShotCountEnraged : BD(e)->laserBlastShotCountNormal; }

// Zorax.OnAttackEnd (true: handled): the laser blast's next shot (a grudge in between, or the recovery)
static bool zoraxOnAttackEnd(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	struct BossState* b = B(e);
	if (b->grudgeReactionActive && z->laserBlastInterruptedByGrudge) {
		e->attackCooldownTimer = 0.3f;
		z->laserBlastInterruptedByGrudge = false;
		b->grudgeReactionActive = false;
		changeState(e, s, ZX_LASER_BLAST_SHOOT);
		return true;
	}
	if (e->c.currentAttack == attackAt(s->attacks, BD(e)->zxLaserBlastAttack)) {
		z->laserBlastCurrentIndex++;
		if (z->laserBlastCurrentIndex < zxShotCount(e)) {
			if (isGrudgeReactionAvailable(e) && b->proximityNearbyCount > 0) {
				z->laserBlastInterruptedByGrudge = true;
				startGrudgeReaction(e, s);
			} else {
				changeState(e, s, ZX_LASER_BLAST_SHOOT);
			}
		} else {
			changeState(e, s, ZX_LASER_BLAST_RECOVERY);
		}
		return true;
	}
	return false;
}

// Zorax.TryTurnToFace (BossHenchman's roaming turn): with its shield up, the wait to turn
static void zoraxTryTurnToFace(Enemy* e, Scene* s)
{
	if (shieldActive(e->shield)) {
		if (zxShouldWaitToTurn(e))
			changeState(e, s, ZX_WAIT_TO_TURN);
	} else {
		charTurnToFace(&e->c, e->target ? &e->target->c.obj : NULL);
	}
}

// ---- Laser blast ----

static void lbVector(int dir, float* x, float* y)
{
	static const float v[LB_COUNT][2] = { { 1, 0 }, { 1, 1 }, { 1, -1 }, { -1, 0 }, { -1, 1 }, { -1, -1 } };
	*x = v[dir][0];
	*y = v[dir][1];
}

static int lbDirectionToPlayer(const Enemy* e, const Player* p)
{
	float vx = p->c.obj.pos.x - e->c.obj.pos.x, vy = p->c.obj.pos.y - e->c.obj.pos.y;
	if (vx != 0 || vy != 0) { // (NormalizedOrZero)
		float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy));
		vx *= inv;
		vy *= inv;
	}
	const float pi = 3.14159265358979323846f;
	float a = vec2Angle(vx, vy);
	if (a < 0)
		a += pi * 2.0f;
	float m = pi / 180.0f * 22.5f;
	if (vx > 0) {
		if (a > m && a < pi)
			return LB_DOWN_RIGHT;
		if (a < pi * 2.0f - m && a > pi)
			return LB_UP_RIGHT;
		return LB_RIGHT;
	}
	if (vx < 0) {
		if (a < pi - m)
			return LB_DOWN_LEFT;
		if (a > pi + m)
			return LB_UP_LEFT;
		return LB_LEFT;
	}
	return isFacingRight(e) ? LB_RIGHT : LB_LEFT;
}

static const char* lbAnim(const Enemy* e, int dir)
{
	const LvlBoss* d = BD(e);
	if (dir == LB_DOWN_RIGHT || dir == LB_DOWN_LEFT)
		return d->laserBlastGunShotDiagonalDownAnim;
	if (dir == LB_UP_RIGHT || dir == LB_UP_LEFT)
		return d->laserBlastGunShotDiagonalUpAnim;
	return d->laserBlastGunShotForwardAnim;
}

static void lbExcludeByHistory(ZoraxState* z)
{
	for (int h = 0; h < z->laserBlastHistoryCount; h++)
		for (int i = z->laserBlastChoiceCount - 1; i >= 0; i--)
			if (z->laserBlastChoices[i] == z->laserBlastHistory[h]) {
				memmove(&z->laserBlastChoices[i], &z->laserBlastChoices[i + 1],
				        (size_t)(z->laserBlastChoiceCount - i - 1) * sizeof(int));
				z->laserBlastChoiceCount--;
			}
}

static void lbPopulateChoices(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	const LvlBoss* d = BD(e);
	z->laserBlastChoiceCount = 0;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (p && p->c.obj.active && !charIsDead(&p->c))
			z->laserBlastChoices[z->laserBlastChoiceCount++] = lbDirectionToPlayer(e, p);
	}
	lbExcludeByHistory(z);
	while (z->laserBlastChoiceCount == 0) {
		float l = fminf(d->attackPositionTopLeft[0], d->attackPositionBottomLeft[0]);
		float r = fminf(d->attackPositionTopRight[0], d->attackPositionBottomRight[0]);
		float t = fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]);
		float b = fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]);
		Vec3 p = pos(e);
		bool nearL = p.x <= l + 80, nearR = p.x >= r - 80, nearT = p.y <= t + 52, nearB = p.y >= b - 52;
		for (int dir = 0; dir < LB_COUNT; dir++) {
			float vx, vy;
			lbVector(dir, &vx, &vy);
			if (!(vx < 0 && nearL) && !(vx > 0 && nearR) && !(vy < 0 && nearT) && !(vy > 0 && nearB))
				z->laserBlastChoices[z->laserBlastChoiceCount++] = dir;
		}
		lbExcludeByHistory(z);
		if (z->laserBlastChoiceCount == 0 && z->laserBlastHistoryCount > 0) {
			memmove(&z->laserBlastHistory[0], &z->laserBlastHistory[1], (size_t)(z->laserBlastHistoryCount - 1) * sizeof(int));
			z->laserBlastHistoryCount--;
		}
	}
}

// Zorax.GetAttackAnimations: the laser blast's shot, for its direction (no loop, no recovery)
static bool zoraxAttackAnimations(const Character* c, const AttackStats* a, const char** anim, const char** loop,
                                  const char** recovery)
{
	const Enemy* e = (const Enemy*)c;
	if (!isZorax(e) || a != attackAt(c->scene->attacks, BD(e)->zxLaserBlastAttack))
		return false;
	*anim = lbAnim(e, e->boss->zx->laserBlastShotDirection);
	*loop = "";
	*recovery = "";
	return true;
}

// Zorax.GetProjectileSpawnDirection: the laser blast's shots go its way
static bool zoraxShotDirection(Enemy* e, Scene* s, const AttackStats* pa, Vec3* dir)
{
	const AttackStats* lb = attackAt(s->attacks, BD(e)->zxLaserBlastAttack);
	if (!lb || pa != attackAt(s->attacks, lb->projectileAttack))
		return false;
	float x, y;
	lbVector(ZX(e)->laserBlastShotDirection % LB_COUNT, &x, &y);
	float inv = 1.0f / (float)sqrt((double)(x * x + y * y));
	*dir = (Vec3){ x * inv, y * inv, 0 };
	return true;
}

static float zxAnimSpeed(const Enemy* e, bool withGrudge)
{
	return isEnraged(e) || (withGrudge && isGrudgeReactionAvailable(e)) ? BD(e)->enragedMovementSpeedFactor : 1.0f;
}

static void zxStateLaserBlastAntic(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		play(e, BD(e)->laserBlastGunAnticAnim);
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		bossSetAnimationSpeed(e, zxAnimSpeed(e, false));
		z->laserBlastCurrentIndex = 0;
		z->laserBlastHistoryCount = 0;
		z->laserBlastChoiceCount = 0;
		c->hasArmor = true;
		break;
	case STEP_TICK:
		bossSetAnimationSpeed(e, zxAnimSpeed(e, false));
		if (c->anim.finished)
			changeState(e, s, ZX_LASER_BLAST_SHOOT);
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		if (c->nextState != ZX_LASER_BLAST_RECOVERY && c->nextState != ZX_LASER_BLAST_SHOOT)
			stopAction(e, s);
		c->hasArmor = false;
		break;
	}
}

static void zxStateLaserBlastShoot(Enemy* e, Scene* s, int step, float dt)
{
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = attackAt(s->attacks, BD(e)->zxLaserBlastAttack);
		if (z->laserBlastCurrentIndex == 0 && e->target) {
			z->laserBlastShotDirection = lbDirectionToPlayer(e, e->target);
		} else {
			lbPopulateChoices(e, s);
			z->laserBlastShotDirection =
				z->laserBlastChoices[sceneRandomInt(s, "Zorax.StateLaserBlastShoot", 0, z->laserBlastChoiceCount - 1)];
		}
		if (z->laserBlastHistoryCount < LB_COUNT)
			z->laserBlastHistory[z->laserBlastHistoryCount++] = z->laserBlastShotDirection;
		while (z->laserBlastHistoryCount >= 3) {
			memmove(&z->laserBlastHistory[0], &z->laserBlastHistory[1], (size_t)(z->laserBlastHistoryCount - 1) * sizeof(int));
			z->laserBlastHistoryCount--;
		}
		charSetFlipped(c, z->laserBlastShotDirection >= LB_LEFT && z->laserBlastShotDirection <= LB_UP_LEFT);
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		c->hasArmor = true;
		break;
	case STEP_TICK:
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		if (c->nextState != ZX_LASER_BLAST_RECOVERY && c->nextState != ZX_LASER_BLAST_SHOOT)
			stopAction(e, s);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void zxStateLaserBlastRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		play(e, BD(e)->laserBlastGunRecoveryAnim);
		c->hasArmor = true;
		break;
	case STEP_TICK:
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		if (c->anim.finished) {
			if (zxSafetyReactionAvailable(e))
				startAction(e, s, ZX_ACTION_SAFETY);
			else
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		c->hasArmor = false;
		break;
	}
}

static void zxStateStampede(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		play(e, "Stampede");
		z->stampedeFlagCount = 0;
		z->stampedeSpawnIndex = 0;
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		break;
	case STEP_TICK:
		bossSetAnimationSpeed(e, zxAnimSpeed(e, true));
		if (c->anim.finished) {
			if (!z->stampedeActive)
				zxStartStampede(e, s);
			if (zxSafetyReactionAvailable(e))
				startAction(e, s, ZX_ACTION_SAFETY);
			else
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
}

static void zxStateSpawnShield(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ZoraxState* z = ZX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		play(e, "Shieldcreate");
		shieldCreate(e->shield);
		z->canSpawnShield = false;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			z->safetyCooldownTimer = fmaxf(z->safetyCooldownTimer, 0.3f);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		break;
	}
}

static void zxStatePokeAttack(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->specialAttack3;
		damageInfoRefresh(&e->c.currentPokeAttackDamage, false);
	}
	baseStateAttack(e, s, step, dt);
}

// Zorax's states and overrides of BossHenchman's (true: handled)
static bool zoraxRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:
	case HENCH_ROAMING:
		if (step == STEP_TICK && zxShouldWaitToTurn(e)) {
			changeState(e, s, ZX_WAIT_TO_TURN);
			return true;
		}
		return false;
	case ZX_LASER_BLAST_ANTIC:    zxStateLaserBlastAntic(e, s, step, dt); return true;
	case ZX_LASER_BLAST_SHOOT:    zxStateLaserBlastShoot(e, s, step, dt); return true;
	case ZX_LASER_BLAST_RECOVERY: zxStateLaserBlastRecovery(e, s, step, dt); return true;
	case ZX_STAMPEDE:             zxStateStampede(e, s, step, dt); return true;
	case ZX_SPAWN_SHIELD:         zxStateSpawnShield(e, s, step, dt); return true;
	case ZX_POKE_ATTACK:          zxStatePokeAttack(e, s, step, dt); return true;
	case ZX_WAIT_TO_TURN:         stateWaitToTurn(e, s, step, dt, F(e)->waitToTurnDuration); return true;
	}
	return false;
}

// Zorax.CleanupSpawnedObjects (after Boss's): the stampede stops, and every Triceraton goes down
static void zoraxCleanupSpawnedObjects(Enemy* e, Scene* s)
{
	ZoraxState* z = ZX(e);
	z->stampedeActive = false;
	z->lastStampedeTimer = 0;
	for (int i = 0; i < s->objectCount; i++) { // (GetGameObjectsOfType<Triceraton>: the enforcers too, active or not)
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && isTriceraton((Enemy*)o) && !isInStateKO(&((Enemy*)o)->c))
			changeState((Enemy*)o, s, koStateOf((Enemy*)o)); // (Enemy.Kill)
	}
}

// Zorax.OnAttackOutcome (after Character's): a jumping victim on its horns gets poked; a poke's sparks
static void zoraxOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	Character* c = C(e);
	if (r->valid && r->victim && r->result == RESULT_POKE_TRIGGERED &&
	    (c->state == ENEMY_IDLE || c->state == HENCH_ROAMING) && victimIsJumping(r->victim)) {
		if (r->victim->kind == OBJ_PLAYER) {
			setTarget(e, s, (Player*)r->victim);
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		}
		changeState(e, s, ZX_POKE_ATTACK);
	}
	if (r->valid && r->victim && r->result == RESULT_POKE_HURT) {
		float y = fmaxf(r->victim->pos.y, pos(e).y);
		Rect o = r->overlap;
		o.y = (int)y - o.y - o.h;
		int x = sceneRandomInt(s, "Zorax.OnAttackOutcome", o.x, o.x + o.w);
		int z = sceneRandomInt(s, "Zorax.OnAttackOutcome", o.y, o.y + o.h);
		FX* fx = fxSpawn(s, F(e)->pokeFXPath, (Vec3){ (float)x, y + 0.1f, (float)z - 0.1f });
		if (fx)
			fx->obj.flipped = c->obj.flipped;
	}
}
