// Baxter: the twelfth stage's boss (a BossHenchman). He flies (no gravity until he's down), bobbing as he hovers, and
// swoops low to punch with his gun. His special is a quick fire: from the arena's corner (or side) nearest him, he
// sweeps across to the opposite one, shooting all the way, a few times over. His super special has him summon
// mousers, then hop into his capsule and fire the cannons (BaxterLaser, statichazard.c) a few times, one at a time or,
// enraged, the frenzy ones, every so often all at once. Included at the end of enemy.c (after zorax.inl).

enum { BX_SHOOT_MOVE_TO_START = 28, BX_SHOOT_START_WAIT, BX_SHOOT_MOVE, BX_SHOOT, BX_SHOOT_WAIT, BX_SPAWN_MOUSERS,
       BX_CAPSULE_ENTER, BX_LAZER_MOVE_IN, BX_LAZER_FIRE, BX_LAZER_MOVE_OUT, BX_LAZER_FRENZY_MOVE_IN,
       BX_LAZER_FRENZY_FIRE, BX_LAZER_FRENZY_MOVE_OUT, BX_CAPSULE_EXIT };
enum { BX_ACTION_QUICK_FIRE = 4, BX_ACTION_SPAWN_MOUSERS, BX_ACTION_ENTER_CAPSULE, BX_ACTION_LAZERS };

#define BX_MAX_LASERS 8

typedef struct BaxterState {
	const AttackStats* shootAttack;
	float              hoverTimer;
	float              desiredHeightEnd, desiredHeightStart, desiredHeightAccumulatedTime, desiredHeightEaseDuration;
	bool               spawnMouserAtPositionA;
	float              spawnMouserTimer;
	int                spawnedMouserCount, spawnMouserDesiredAmount;
	BaxterLaser*       lasers[BX_MAX_LASERS], *lasersFrenzy[BX_MAX_LASERS];
	int                laserCount, laserFrenzyCount;
	BaxterLaser*       currentLaser;
	int                laserShotCount;
	float              shootDiagonal[4][2], shootDiagonalMatching[4][2], shootHorizontal[2][2], shootHorizontalMatching[2][2];
	float              shootStart[2], shootEnd[2];
	int8_t             shootPositionDiagonal; // -1: none (bool?)
	int                shootWaveCount, shootCount;
	int16_t            stateToReturnToOnHurtEnd; // -1: none (byte?)
	bool               isPlayerKOSoundPlayed;
} BaxterState;

static bool isBaxter(const Enemy* e) { return e->boss && e->boss->bx; }
static BaxterState* BX(Enemy* e) { return e->boss->bx; }

// Baxter.Init: his quick fire, and where it starts and ends (the arena's corners, or its sides' middles)
static void baxterInit(Enemy* e, const AttackList* attacks)
{
	BaxterState* x = calloc(1, sizeof(BaxterState));
	e->boss->bx = x;
	if (!x)
		return;
	const LvlBoss* d = BD(e);
	x->shootAttack = attackAt(attacks, d->bxShootAttack);
	const float* bl = d->attackPositionBottomLeft, *br = d->attackPositionBottomRight, *tl = d->attackPositionTopLeft,
	           *tr = d->attackPositionTopRight;
	const float* diag[4] = { bl, br, tl, tr }, *match[4] = { tr, tl, br, bl };
	for (int i = 0; i < 4; i++) {
		x->shootDiagonal[i][0] = diag[i][0];
		x->shootDiagonal[i][1] = diag[i][1];
		x->shootDiagonalMatching[i][0] = match[i][0];
		x->shootDiagonalMatching[i][1] = match[i][1];
	}
	x->shootHorizontal[0][0] = (bl[0] + tl[0]) * 0.5f;
	x->shootHorizontal[0][1] = (bl[1] + tl[1]) * 0.5f;
	x->shootHorizontal[1][0] = (br[0] + tr[0]) * 0.5f;
	x->shootHorizontal[1][1] = (br[1] + tr[1]) * 0.5f;
	for (int k = 0; k < 2; k++) {
		x->shootHorizontalMatching[0][k] = x->shootHorizontal[1][k];
		x->shootHorizontalMatching[1][k] = x->shootHorizontal[0][k];
	}
	x->shootPositionDiagonal = -1;
	x->stateToReturnToOnHurtEnd = -1;
	// (GravityAcceleration, GravityMaxSpeed: none until he's down)
	e->cls.gravityAcceleration = 0;
	e->cls.gravityMaxSpeed = 0;
}

// Baxter.GravityAcceleration / GravityMaxSpeed: the game's once he's down
static void baxterHPChanged(Enemy* e)
{
	e->cls.gravityAcceleration = isKO(e) ? gSettings.gravityAcceleration : 0.0f;
	e->cls.gravityMaxSpeed = isKO(e) ? gSettings.gravityMaxSpeed : 0.0f;
}

static SceneObject* bxObjectByName(Scene* s, const char* name)
{
	for (int i = 0; i < s->objectCount; i++)
		if (s->objects[i]->name && !strcmp(s->objects[i]->name, name))
			return s->objects[i];
	return NULL;
}

// The BaxterControls panel (drawing only): hidden while he's at the cannons
static void bxSetControlsVisible(Scene* s, bool visible)
{
	SceneObject* o = bxObjectByName(s, "BaxterControls");
	if (o && o->kind == OBJ_BASICANIM)
		((BasicAnim*)o)->anim.visible = visible;
}

// Baxter.Reset (after BossHenchman's)
static void baxterReset(Enemy* e, Scene* s)
{
	BaxterState* x = BX(e);
	x->laserCount = x->laserFrenzyCount = 0;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_BAXTER_LASER)
			continue;
		BaxterLaser* l = (BaxterLaser*)o;
		if (l->data->isFrenzy) {
			if (x->laserFrenzyCount < BX_MAX_LASERS)
				x->lasersFrenzy[x->laserFrenzyCount++] = l;
		} else if (x->laserCount < BX_MAX_LASERS) {
			x->lasers[x->laserCount++] = l;
		}
	}
	x->hoverTimer = 0;
	x->stateToReturnToOnHurtEnd = -1;
	x->desiredHeightEnd = (float)BD(e)->flyHeight;
	x->desiredHeightAccumulatedTime = 0;
	for (int i = 0; i < x->laserCount; i++)
		baxterLaserHide(x->lasers[i]);
	for (int i = 0; i < x->laserFrenzyCount; i++)
		baxterLaserHide(x->lasersFrenzy[i]);
	x->shootWaveCount = 0;
	x->isPlayerKOSoundPlayed = false;
	baxterHPChanged(e);
}

// Baxter.Tick (after BossHenchman's): hovering, and easing toward the height he wants
static void baxterTick(Enemy* e, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	if (isKO(e) || B(e)->deathState != BOSS_DEATH_NOT_DEAD)
		return;
	if (!isInStateKnockdown(c) && !c->currentAttack && (c->collisionMask & COL_PLAYFIELD)) {
		c->animOffset = (Vec3){ 0, 0, (float)sin((double)(x->hoverTimer * 5.0f)) * 8.0f };
		x->hoverTimer += dt;
	}
	if (!charIsFrozen(c) && c->obj.pos.z != x->desiredHeightEnd && x->desiredHeightEaseDuration > 0) {
		float v = x->desiredHeightAccumulatedTime += dt / x->desiredHeightEaseDuration;
		Vec3 p = c->obj.pos;
		p.z = easeInSine(x->desiredHeightStart, x->desiredHeightEnd, v < 0 ? 0 : v > 1 ? 1 : v);
		charSetPosition(c, p);
	}
}

static void bxSetNewDesiredHeight(Enemy* e, float height)
{
	BaxterState* x = BX(e);
	x->desiredHeightEnd = height;
	x->desiredHeightStart = pos(e).z;
	x->desiredHeightAccumulatedTime = 0;
	x->desiredHeightEaseDuration = 0.5f;
}

// Baxter.SpawnMouser: one of his summons, jumping in where told
static void bxSpawnMouser(Enemy* e, Scene* s, Vec3 at, bool flipped)
{
	struct BossState* b = B(e);
	if (BD(e)->bxMouserPool < 0)
		return;
	charResetSpeed(&e->c);
	SceneObject* o = sceneSpawnPooled(s, BD(e)->bxMouserPool, at);
	if (!o || o->kind != OBJ_ENEMY)
		return;
	Enemy* m = (Enemy*)o;
	m->trigger = TRIG_CAMERA_VIEW;
	m->strategy = STRAT_JUMP;
	charSetFlipped(&m->c, flipped);
	m->creator = e;
	if (b->activeSummonCount < BOSS_MAX_SUMMONS)
		b->activeSummons[b->activeSummonCount++] = o;
}

static float bxShootSpeed(const Enemy* e) { return isEnraged(e) ? BD(e)->shootMovementSpeedEnraged : BD(e)->shootMovementSpeedNormal; }
static float bxShootAccel(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->shootMovementAccelerationEnraged : BD(e)->shootMovementAccelerationNormal;
}

// Baxter.OnAttackRecoveryStart (after Character's): his punch's recovery holds him in place
static void baxterOnAttackRecoveryStart(Enemy* e)
{
	Character* c = C(e);
	if (c->currentAttack == B(e)->standardAttack)
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
}

// Baxter.OnAttackEnd (true: handled): a shot of the quick fire done, on with the sweep
static bool baxterOnAttackEnd(Enemy* e, Scene* s)
{
	if (e->c.currentAttack != BX(e)->shootAttack)
		return false;
	changeState(e, s, BX_SHOOT_MOVE);
	return true;
}

// Baxter.OnHurtEnd (true: handled, BossHenchman's not to follow): hurt mid-special, back to it
static bool baxterOnHurtEnd(Enemy* e, Scene* s)
{
	BaxterState* x = BX(e);
	if (!isGrudgeReactionAvailable(e) && x->stateToReturnToOnHurtEnd >= 0) {
		changeState(e, s, (uint8_t)x->stateToReturnToOnHurtEnd);
		return true;
	}
	x->stateToReturnToOnHurtEnd = -1;
	return false;
}

// Baxter.GetWalkAnim (NULL: Enemy's)
static const char* baxterWalkAnim(const Enemy* e)
{
	if (e->c.currentAttack == e->boss->bx->shootAttack) {
		if (animIs(e, getIdleAnim(&e->c)))
			return "Quickfirestart";
		if (animIs(e, "Quickfirestart"))
			return "Quickfireloop";
	}
	return NULL;
}

// Baxter.SelectSpecial: the quick fire
static void baxterSelectSpecial(Enemy* e)
{
	if (B(e)->currentPattern == PATTERN_SPECIAL_ATTACK)
		B(e)->specialCurrent = BX_ACTION_QUICK_FIRE;
}

// Baxter.StartSuperSpecial: mousers, unless he has enough out; else the quick fire
static void baxterStartSuperSpecial(Enemy* e, Scene* s)
{
	startAction(e, s, B(e)->activeSummonCount < BD(e)->summonMaxCount ? BX_ACTION_SPAWN_MOUSERS : BX_ACTION_QUICK_FIRE);
}

// Baxter.StartAction (true: his own)
static bool baxterStartAction(Enemy* e, Scene* s, uint8_t action)
{
	BaxterState* x = BX(e);
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case BX_ACTION_QUICK_FIRE: {
		float best = FLT_MAX;
		Vec3 p = pos(e);
		if ((x->shootPositionDiagonal < 0 && sceneRandomDouble(s, "Baxter.StartAction") < 0.5) || x->shootPositionDiagonal == 0) {
			for (int i = 0; i < 4; i++) {
				float d = dist2(x->shootDiagonal[i][0], x->shootDiagonal[i][1], p.x, p.y);
				if (d < best) {
					best = d;
					x->shootStart[0] = x->shootDiagonal[i][0];
					x->shootStart[1] = x->shootDiagonal[i][1];
					x->shootEnd[0] = x->shootDiagonalMatching[i][0];
					x->shootEnd[1] = x->shootDiagonalMatching[i][1];
				}
			}
			x->shootPositionDiagonal = 1;
		} else {
			for (int i = 0; i < 2; i++) {
				float d = dist2(x->shootHorizontal[i][0], x->shootHorizontal[i][1], p.x, p.y);
				if (d < best) {
					best = d;
					x->shootStart[0] = x->shootHorizontal[i][0];
					x->shootStart[1] = x->shootHorizontal[i][1];
					x->shootEnd[0] = x->shootHorizontalMatching[i][0];
					x->shootEnd[1] = x->shootHorizontalMatching[i][1];
				}
			}
			x->shootPositionDiagonal = 0;
		}
		changeState(e, s, BX_SHOOT_MOVE_TO_START);
		return true;
	}
	case BX_ACTION_ENTER_CAPSULE:
		changeState(e, s, BX_CAPSULE_ENTER);
		return true;
	case BX_ACTION_SPAWN_MOUSERS:
		changeState(e, s, BX_SPAWN_MOUSERS);
		return true;
	}
	return false;
}

// Baxter.StopAction (before BossHenchman's)
static void baxterStopAction(Enemy* e)
{
	if (B(e)->currentPattern == PATTERN_SPECIAL_ATTACK)
		BX(e)->shootPositionDiagonal = -1;
}

// Baxter.AnimationMessageReceived: "Summon", a mouser at one spot, the next at the other
static void baxterOnSummon(Enemy* e, Scene* s)
{
	BaxterState* x = BX(e);
	const LvlBoss* d = BD(e);
	const float* v = x->spawnMouserAtPositionA ? d->mouserSpawnPointA : d->mouserSpawnPointB;
	bxSpawnMouser(e, s, (Vec3){ v[0], v[1], v[2] }, !x->spawnMouserAtPositionA);
	x->spawnMouserAtPositionA = !x->spawnMouserAtPositionA;
	x->spawnedMouserCount++;
}

// Baxter.ProcessMessage (27): a player knocked out while he's around, his line (once)
static void baxterOnAttackResult(Enemy* e, Scene* s, const AttackResult* r)
{
	BaxterState* x = BX(e);
	if (!x->isPlayerKOSoundPlayed && e->c.obj.active && e->c.obj.visibleOnScreen && canUpdateSummons(e) && r->victim &&
	    r->victim->kind == OBJ_PLAYER && charIsDead((const Character*)r->victim)) {
		scenePlaySound(s, BD(e)->playerKOSound);
		x->isPlayerKOSoundPlayed = true;
	}
}

// Baxter.ProcessMessage (109): a cannon to fire (int.MaxValue: all the frenzy ones; 999000 up: a frenzy one)
static void bxFireLaser(Enemy* e, int value)
{
	BaxterState* x = BX(e);
	if (value == 0x7FFFFFFF) {
		for (int i = 0; i < x->laserFrenzyCount; i++)
			baxterLaserFire(x->lasersFrenzy[i]);
		x->currentLaser = x->laserFrenzyCount > 0 ? x->lasersFrenzy[0] : NULL;
	} else if (value >= 999000) {
		x->currentLaser = x->lasersFrenzy[value - 999000];
		baxterLaserFire(x->currentLaser);
	} else {
		x->currentLaser = x->lasers[value];
		baxterLaserFire(x->currentLaser);
	}
}

// Baxter.BossDeathStateStaggering (after Boss's): the game's gravity
static void baxterDeathStaggering(Enemy* e)
{
	Character* c = C(e);
	c->accel = (Vec3){ 0, 0, gSettings.gravityAcceleration };
	c->maxSpeed = (Vec3){ 0, 0, gSettings.gravityMaxSpeed };
}

// ---- States ----

static void bxMoveToward(Enemy* e, const float* dest, bool walk)
{
	Vec3 p = pos(e);
	float dx = dest[0] - p.x, dy = dest[1] - p.y;
	normalize(&dx, &dy);
	bool flip = e->c.cls->turnAnim[0] == 0;
	if (walk)
		walkInDirection(e, dx, dy, bxShootSpeed(e), bxShootAccel(e), flip);
	else
		moveInDirection(e, dx, dy, bxShootSpeed(e), bxShootAccel(e), flip);
}

static bool bxCameraCollided(const Enemy* e) { return e->c.col.camera.x != 0 || e->c.col.camera.y != 0 || e->c.col.camera.z != 0; }

static void bxFaceArenaCenter(Enemy* e)
{
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	charTurnToFacePosition(&e->c, (Vec3){ cx, cy, 0 });
}

static void bxStateShootMoveToStart(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		setSeekDestination(e, true, x->shootStart[0], x->shootStart[1]);
		startIdleMovement(e);
		play(e, getIdleAnim(c));
		x->stateToReturnToOnHurtEnd = BX_SHOOT_MOVE_TO_START;
		break;
	case STEP_TICK:
		if (e->hasSeekDestination)
			bxMoveToward(e, e->seekDestination, true);
		if (hasReachedSeekDestination(e) || bxCameraCollided(e)) {
			charSetPosition(c, (Vec3){ x->shootStart[0], x->shootStart[1], c->obj.pos.z });
			changeState(e, s, BX_SHOOT_START_WAIT);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		break;
	}
}

static void bxStateShootStartWait(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		startIdleMovement(e);
		play(e, getIdleAnim(c));
		bxFaceArenaCenter(e);
		x->shootCount = 0;
		c->localTimer = 0.5f;
		x->stateToReturnToOnHurtEnd = BX_SHOOT_MOVE;
		break;
	case STEP_TICK:
		if (c->anim.finished)
			play(e, getIdleAnim(c));
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, BX_SHOOT_MOVE);
		break;
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		break;
	}
}

static void bxStateShootMove(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		setSeekDestination(e, true, x->shootEnd[0], x->shootEnd[1]);
		play(e, c->previousState == BX_SHOOT_START_WAIT ? "Quickfirestart" : "Quickfireloop");
		c->localTimer = isEnraged(e) ? BD(e)->shootDelayEnraged : BD(e)->shootDelayNormal;
		x->stateToReturnToOnHurtEnd = BX_SHOOT_MOVE;
		break;
	case STEP_TICK:
		if (c->anim.finished && animIs(e, "Quickfirestart"))
			play(e, "Quickfireloop");
		c->localTimer -= dt;
		if (c->localTimer <= 0 && ++x->shootCount < BD(e)->shootAmount) {
			changeState(e, s, BX_SHOOT);
			break;
		}
		if (e->hasSeekDestination)
			bxMoveToward(e, e->seekDestination, false);
		if (hasReachedSeekDestination(e) || bxCameraCollided(e)) {
			charSetPosition(c, (Vec3){ x->shootEnd[0], x->shootEnd[1], c->obj.pos.z });
			changeState(e, s, BX_SHOOT_WAIT);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		c->currentAttack = NULL;
		break;
	}
}

static void bxStateShoot(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		setSeekDestination(e, true, x->shootEnd[0], x->shootEnd[1]);
		c->currentAttack = x->shootAttack;
		x->stateToReturnToOnHurtEnd = BX_SHOOT_MOVE;
		break;
	case STEP_TICK:
		bxMoveToward(e, e->seekDestination, false);
		break;
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void bxStateShootWait(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		stopAction(e, s);
		startIdleMovement(e);
		play(e, "Quickfireend");
		bxFaceArenaCenter(e);
		setSeekDestination(e, false, 0, 0);
		c->localTimer = 0.5f;
		x->stateToReturnToOnHurtEnd = BX_SHOOT_MOVE;
		break;
	case STEP_TICK:
		if (c->anim.finished)
			play(e, getIdleAnim(c));
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			int repeat = isEnraged(e) ? BD(e)->shootWaveRepeatEnraged : BD(e)->shootWaveRepeatNormal;
			if ((float)(++x->shootWaveCount) < (float)repeat) {
				startAction(e, s, BX_ACTION_QUICK_FIRE);
				break;
			}
			x->shootWaveCount = 0;
			x->stateToReturnToOnHurtEnd = -1;
			startSuperSpecial(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		break;
	}
}

static void bxStateSpawnMousers(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		bxSetNewDesiredHeight(e, (float)d->flyHeight);
		x->spawnMouserAtPositionA = sceneRandomDouble(s, "Baxter.StateSpawnMousers") < 0.5;
		x->spawnedMouserCount = 0;
		Range r = isEnraged(e) ? d->mouserSpawnAmountEnraged : d->mouserSpawnAmountNormal;
		x->spawnMouserDesiredAmount = sceneRandomInt(s, "Baxter.StateSpawnMousers", (int)r.min, (int)r.max);
		int n = 0;
		for (int i = 0; i < s->objectCount; i++) { // (GetGameObjectsOfType<Mouser>: the active ones)
			SceneObject* o = s->objects[i];
			if (o->kind == OBJ_ENEMY && o->active && isMouserFamily((Enemy*)o))
				n++;
		}
		x->spawnMouserDesiredAmount -= n;
		x->spawnMouserTimer = isEnraged(e) ? d->mouserSpawnDelayEnraged : d->mouserSpawnDelayNormal;
		startIdleMovement(e);
		play(e, getIdleAnim(c));
		c->hasArmor = true;
		break;
	}
	case STEP_TICK: {
		Vec3 capsule = { d->capsulePosition[0], d->capsulePosition[1], d->capsulePosition[2] };
		if (x->spawnMouserDesiredAmount <= 0) {
			startHop3D(e, s, BX_ACTION_ENTER_CAPSULE, capsule);
			break;
		}
		x->spawnMouserTimer -= dt;
		if (x->spawnMouserTimer <= 0 && animIs(e, getIdleAnim(c)))
			play(e, "Summon");
		if (c->anim.finished && animIs(e, "Summon")) {
			play(e, getIdleAnim(c));
			if (x->spawnedMouserCount >= x->spawnMouserDesiredAmount)
				startHop3D(e, s, BX_ACTION_ENTER_CAPSULE, capsule);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
}

// (The capsule states: at the capsule, out of the playfield, unhurt)
static void bxAtCapsule(Enemy* e, Scene* s)
{
	const LvlBoss* d = BD(e);
	Character* c = C(e);
	charSetPosition(c, (Vec3){ d->capsulePosition[0], d->capsulePosition[1], d->capsulePosition[2] });
	c->collisionMask &= ~COL_PLAYFIELD;
	c->animOffset = (Vec3){ 0, 0, 0 };
	(void)s;
}

static void bxOverlayReplayIfHidden(Enemy* e)
{
	struct BossState* b = B(e);
	if (b->hasBlastFX && !b->blastFX.visible)
		animatorReplay(&b->blastFX);
}

static void bxStopOverlay(Enemy* e)
{
	if (B(e)->hasBlastFX)
		animatorStop(&B(e)->blastFX);
}

static void bxStateCapsuleEnter(Enemy* e, Scene* s, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		x->desiredHeightEaseDuration = 0;
		bxAtCapsule(e, s);
		play(e, "Cabinin");
		if (B(e)->hasBlastFX)
			animatorReplay(&B(e)->blastFX);
		c->canBeHurt = false;
		c->canBeMovedByClientAttack = false;
		c->localTimer = 1;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, isEnraged(e) ? BX_LAZER_FRENZY_MOVE_IN : BX_LAZER_MOVE_IN);
		break;
	case STEP_DESTRUCTOR:
		c->collisionMask |= COL_PLAYFIELD;
		c->canBeHurt = true;
		c->canBeMovedByClientAttack = true;
		break;
	}
}

// LazerMoveIn and LazerFrenzyMoveIn: at the controls, his cannons sliding in
static void bxStateLazerMoveIn(Enemy* e, Scene* s, int step, float dt, bool frenzy)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bxAtCapsule(e, s);
		bxOverlayReplayIfHidden(e);
		c->canBeHurt = false;
		play(e, "Controls");
		bxSetControlsVisible(s, false);
		x->laserShotCount = 0;
		for (int i = 0; i < (frenzy ? x->laserFrenzyCount : x->laserCount); i++)
			baxterLaserShow(frenzy ? x->lasersFrenzy[i] : x->lasers[i]);
		c->localTimer = 1;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, frenzy ? BX_LAZER_FRENZY_FIRE : BX_LAZER_FIRE);
		break;
	case STEP_DESTRUCTOR:
		c->collisionMask |= COL_PLAYFIELD;
		c->canBeHurt = true;
		break;
	}
}

// LazerFire and LazerFrenzyFire: one cannon at a time (the frenzy: all of them every so often), until enough fired
static void bxStateLazerFire(Enemy* e, Scene* s, int step, float dt, bool frenzy)
{
	(void)dt;
	BaxterState* x = BX(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bxAtCapsule(e, s);
		bxOverlayReplayIfHidden(e);
		for (int i = 0; i < (frenzy ? x->laserFrenzyCount : x->laserCount); i++) {
			BaxterLaser* l = frenzy ? x->lasersFrenzy[i] : x->lasers[i];
			if (baxterLaserIsHidden(l))
				baxterLaserShow(l);
		}
		c->canBeHurt = false;
		x->currentLaser = NULL;
		break;
	case STEP_TICK:
		if (!x->currentLaser) {
			if (!frenzy)
				bxFireLaser(e, sceneRandomInt(s, "Baxter.StateLazerFire", 0, x->laserCount - 1));
			else if ((x->laserShotCount + 1) % d->laserShootAllFrequency == 0)
				bxFireLaser(e, 0x7FFFFFFF);
			else
				bxFireLaser(e, 999000 + sceneRandomInt(s, "Baxter.StateLazerFrenzyFire", 0, x->laserFrenzyCount - 1));
		} else if (baxterLaserHasFired(x->currentLaser)) {
			x->laserShotCount++;
			x->currentLaser = NULL;
			if (x->laserShotCount >= (frenzy ? d->laserShootCountEnraged : d->laserShootCountNormal))
				changeState(e, s, frenzy ? BX_LAZER_FRENZY_MOVE_OUT : BX_LAZER_MOVE_OUT);
		}
		break;
	case STEP_DESTRUCTOR:
		c->collisionMask |= COL_PLAYFIELD;
		c->canBeHurt = true;
		break;
	}
}

// LazerMoveOut and LazerFrenzyMoveOut: the cannons slide away, then out of the capsule
static void bxStateLazerMoveOut(Enemy* e, Scene* s, int step, float dt, bool frenzy)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	struct BossState* b = B(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		bxAtCapsule(e, s);
		bxOverlayReplayIfHidden(e);
		c->canBeHurt = false;
		for (int i = 0; i < (frenzy ? x->laserFrenzyCount : x->laserCount); i++)
			baxterLaserHide(frenzy ? x->lasersFrenzy[i] : x->lasers[i]);
		c->localTimer = 1;
		break;
	case STEP_TICK:
		if (b->hasBlastFX && b->blastFX.finished)
			bxStopOverlay(e);
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, BX_CAPSULE_EXIT);
		break;
	case STEP_DESTRUCTOR:
		if (frenzy) {
			bxStopOverlay(e);
			c->canBeHurt = true;
			c->collisionMask |= COL_PLAYFIELD;
		} else {
			c->collisionMask |= COL_PLAYFIELD;
			c->canBeHurt = true;
			bxStopOverlay(e);
		}
		break;
	}
}

static void bxStateCapsuleExit(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 100, 0 }; // (Vector3.UnitY * 100)
		c->collisionMask &= ~COL_PLAYFIELD;
		play(e, "Cabinout");
		bxSetControlsVisible(s, true);
		c->canBeHurt = false;
		c->canBeMovedByClientAttack = false;
		c->localTimer = 0.5f;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0) {
			stopAction(e, s);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->canBeMovedByClientAttack = true;
		c->collisionMask |= COL_PLAYFIELD;
		bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		break;
	}
}

// Baxter's states and his overrides of BossHenchman's (true: handled)
static bool baxterRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	BaxterState* x = BX(e);
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		bossStateIdle(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
			x->stateToReturnToOnHurtEnd = -1;
		}
		return true;
	case HENCH_ROAMING:
		henchStateRoaming(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		else if (step == STEP_TICK && !e->hasSeekDestination)
			B(e)->roamer.retargetPositionTimer = 0; // (ResetRoamingTargetPosition)
		return true;
	case HENCH_STANDARD_ATTACK:
		henchStateStandardAttack(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			bxSetNewDesiredHeight(e, (float)BD(e)->punchGunFlyHeight);
			x->stateToReturnToOnHurtEnd = -1;
		} else if (step == STEP_DESTRUCTOR) {
			bxSetNewDesiredHeight(e, (float)BD(e)->flyHeight);
		}
		return true;
	case HENCH_HOP:
		henchStateHop(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			x->desiredHeightEaseDuration = 0;
			charResetSpeed(c);
			c->collisionMask &= ~COL_PLAYFIELD;
			x->stateToReturnToOnHurtEnd = -1;
		} else if (step == STEP_DESTRUCTOR) {
			c->collisionMask |= COL_PLAYFIELD;
		}
		return true;
	case BX_SHOOT_MOVE_TO_START:   bxStateShootMoveToStart(e, s, step, dt); return true;
	case BX_SHOOT_START_WAIT:      bxStateShootStartWait(e, s, step, dt); return true;
	case BX_SHOOT_MOVE:            bxStateShootMove(e, s, step, dt); return true;
	case BX_SHOOT:                 bxStateShoot(e, s, step, dt); return true;
	case BX_SHOOT_WAIT:            bxStateShootWait(e, s, step, dt); return true;
	case BX_SPAWN_MOUSERS:         bxStateSpawnMousers(e, s, step, dt); return true;
	case BX_CAPSULE_ENTER:         bxStateCapsuleEnter(e, s, step, dt); return true;
	case BX_LAZER_MOVE_IN:         bxStateLazerMoveIn(e, s, step, dt, false); return true;
	case BX_LAZER_FIRE:            bxStateLazerFire(e, s, step, dt, false); return true;
	case BX_LAZER_MOVE_OUT:        bxStateLazerMoveOut(e, s, step, dt, false); return true;
	case BX_LAZER_FRENZY_MOVE_IN:  bxStateLazerMoveIn(e, s, step, dt, true); return true;
	case BX_LAZER_FRENZY_FIRE:     bxStateLazerFire(e, s, step, dt, true); return true;
	case BX_LAZER_FRENZY_MOVE_OUT: bxStateLazerMoveOut(e, s, step, dt, true); return true;
	case BX_CAPSULE_EXIT:          bxStateCapsuleExit(e, s, step, dt); return true;
	}
	return false;
}
