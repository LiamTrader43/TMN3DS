// Krang (a BossHenchman, the fifteenth stage's first boss) and his torso (KrangTorso, an EnemySpawn). Krang kicks
// and rocket-punches; his super special splits him in two: his legs roam (and kick), while his torso flies about on
// its own (spinning in a tornado, sweeping the floor with its beam); after a while they fuse back. The torso's hurts
// are Krang's. Included at the end of enemy.c (after slash.inl).

enum { KRANG_ROCKET_PUNCH = 28, KRANG_SPLIT_UP_START, KRANG_SPLIT_UP_ROAM, KRANG_FUSION_GO_TO_POSITION, KRANG_FUSION_WAIT,
       KRANG_FUSION };
enum { KRANG_ACTION_STRONG_KICK = 4, KRANG_ACTION_ROCKET_PUNCH, KRANG_ACTION_SPLIT_UP };
enum { KT_SPLIT_UP = 40, KT_TORNADO, KT_TORNADO_STOP, KT_FUSION_GO_TO_POSITION, KT_FUSION_WAIT, KT_FUSION };

typedef struct KrangState {
	const AttackStats* rocketPunchAttack;
	Enemy*             torso;
	float              rocketPunchStartPosition[2];
	bool               hasSplitUp;
	float              splitUpRoamTimer, hideGaugeTimer;
} KrangState;

static bool isKrang(const Enemy* e) { return e->boss && e->boss->krang; }
static KrangState* KR(Enemy* e) { return e->boss->krang; }
static bool isKrangTorso(const Enemy* e) { return F(e)->kind == ENEMY_KRANG_TORSO; }

static void krangInit(Enemy* e, const AttackList* attacks)
{
	KrangState* k = calloc(1, sizeof(KrangState));
	e->boss->krang = k;
	if (k)
		k->rocketPunchAttack = attackAt(attacks, BD(e)->krangRocketPunchAttack);
}

// Krang.Reset (after BossHenchman's): his torso by its name
static void krangReset(Enemy* e, Scene* s)
{
	KrangState* k = KR(e);
	SceneObject* o = sceneLevelObject(s, BD(e)->krangTorsoInstance);
	k->torso = o && o->kind == OBJ_ENEMY ? (Enemy*)o : NULL;
	k->hasSplitUp = false;
}

// Krang.CanGrudgeOnHurtEnd / IsGrudgeReactionAvailable: not while split up
static bool krangSplitUp(const Enemy* e) { return e->boss->krang->hasSplitUp; }

// Krang.ChangePattern (true: ignored): no specials while split up; no special in place of the super special
static bool krangIgnoresPattern(Enemy* e, int pattern)
{
	KrangState* k = KR(e);
	if ((pattern == PATTERN_SPECIAL_ATTACK || pattern == PATTERN_SUPER_SPECIAL_ATTACK) && k->hasSplitUp)
		return true;
	return pattern == PATTERN_SPECIAL_ATTACK && B(e)->currentPattern == PATTERN_SUPER_SPECIAL_ATTACK;
}

// Krang.GetIdleAnim / GetWalkAnim: his legs' own while split up
static const char* krangIdleAnim(const Enemy* e) { return krangSplitUp(e) ? "Splitidle" : e->c.cls->idleAnim; }
static bool krangWalkAnim(const Enemy* e, const char** anim)
{
	if (!isKrang(e) || !krangSplitUp(e))
		return false;
	*anim = "Splitwalk";
	return true;
}

static void krangStartHopToRocketPunch(Enemy* e, Scene* s)
{
	KrangState* k = KR(e);
	float x, y;
	chargeAttackPosition(e, BD(e)->rocketPunchHopNearPlayer, &x, &y);
	k->rocketPunchStartPosition[0] = x;
	k->rocketPunchStartPosition[1] = y;
	startHop2D(e, s, KRANG_ACTION_ROCKET_PUNCH, x, y);
}

// Krang.StartAction (true: his own)
static bool krangStartAction(Enemy* e, Scene* s, uint8_t action)
{
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case KRANG_ACTION_ROCKET_PUNCH:
		krangStartHopToRocketPunch(e, s);
		return true;
	case KRANG_ACTION_SPLIT_UP:
		changeState(e, s, KRANG_SPLIT_UP_START);
		return true;
	}
	return false;
}

// Krang.OnHopEnd (before BossHenchman's)
static void krangOnHopEnd(Enemy* e, Scene* s)
{
	uint8_t next = B(e)->hopNextAction;
	if (next == KRANG_ACTION_ROCKET_PUNCH)
		changeState(e, s, KRANG_ROCKET_PUNCH);
	else if (next == KRANG_ACTION_SPLIT_UP)
		changeState(e, s, KRANG_SPLIT_UP_START);
}

static void krangStateRocketPunch(Enemy* e, Scene* s, int step, float dt)
{
	KrangState* k = KR(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = k->rocketPunchAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = k->rocketPunchAttack ? animDurationByName(e, k->rocketPunchAttack->animLoop) : 0;
		charSetFlipped(c, fabsf(k->rocketPunchStartPosition[0] - d->attackPositionTopRight[0]) < 32.0f ||
		                  fabsf(k->rocketPunchStartPosition[0] - d->attackPositionBottomRight[0]) < 32.0f);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	}
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void ktStartSplitUp(Enemy* t, Scene* s);
static void ktGoToFusionPosition(Enemy* t, Scene* s);
static void ktDoFusion(Enemy* t, Scene* s);
static bool ktIsReadyForFusion(const Enemy* t) { return t->c.state == KT_FUSION_WAIT; }

static void krangStateSplitUpStart(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	KrangState* k = KR(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		enemyReleaseCurrentSlot(e, s);
		charResetSpeed(c);
		play(e, "Splitup");
		c->canBeHurt = false;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			if (k->torso)
				ktStartSplitUp(k->torso, s);
			k->splitUpRoamTimer = BD(e)->splitUpRoamDuration;
			changeState(e, s, KRANG_SPLIT_UP_ROAM);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// Krang.StateSplitUpRoam: his legs roam (grab and wait slots), kicking when they can, until he's beaten or it's
// time (his torso ready) to fuse back
static void krangStateSplitUpRoam(Enemy* e, Scene* s, int step, float dt)
{
	KrangState* k = KR(e);
	struct BossState* b = B(e);
	Character* c = C(e);
	float f = enragedFactor(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		k->hasSplitUp = true;
		c->canBeHurt = false;
		play(e, "Splitlegs");
		changePattern(e, PATTERN_ROAM);
		enemyReleaseCurrentSlot(e, s);
		b->roamer.slotsToAcquire = SLOT_GRAB | SLOT_WAIT;
		roamerStartRoaming(e, s);
		b->roamer.attackReady = true;
		bossSetAnimationSpeed(e, f);
		break;
	case STEP_TICK:
		if (isKO(e)) {
			changeState(e, s, KRANG_FUSION_GO_TO_POSITION);
			break;
		}
		k->splitUpRoamTimer -= dt;
		if (k->splitUpRoamTimer <= 0 && k->torso && k->torso->ktIsReadyToFuse) {
			changeState(e, s, KRANG_FUSION_GO_TO_POSITION);
			break;
		}
		if (bossTryStartAttack(e)) {
			bossSelectAttack(e, s);
			break;
		}
		if (isReadyToAttack(e) && e->target && e->slot) {
			Vec3 v = slotPosition(e->slot, s, e);
			if (isTargetInAttackRange(e, v.x, v.y)) {
				setSeekDestination(e, false, 0, 0);
				changeState(e, s, HENCH_STANDARD_ATTACK);
				break;
			}
		}
		roamerUpdateRoaming(e, s, dt, c->cls->walkSpeed * f * enemyMoveFactor(e), c->cls->walkAcceleration * f * enemyMoveFactor(e));
		b->roamer.attackReady = true;
		if (e->hasSeekDestination) {
			if (isEnraged(e))
				bossSetAnimationSpeed(e, c->anim.playSpeed * BD(e)->enragedMovementSpeedFactor);
			if (e->target) {
				float n = dist2(pos(e).x, pos(e).y, e->target->c.obj.pos.x, e->target->c.obj.pos.y);
				if (F(e)->alwaysFaceTargetDist < 0 || n < e->alwaysFaceTargetDistSqr)
					charFaceObject(c, &e->target->c.obj);
			}
		} else {
			bossSetAnimationSpeed(e, f);
		}
		break;
	case STEP_DESTRUCTOR:
		b->roamer.slotsToAcquire = SLOT_ATTACK | SLOT_WAIT;
		stopWalk(e); // (StopRoaming)
		break;
	}
}

static void krangStateFusionGoToPosition(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	KrangState* k = KR(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		if (k->torso)
			ktGoToFusionPosition(k->torso, s);
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		setSeekDestination(e, true, cx, cy);
		break;
	}
	case STEP_TICK:
		if (e->hasSeekDestination) {
			float vx = e->seekDestination[0] - pos(e).x, vy = e->seekDestination[1] - pos(e).y;
			normalize(&vx, &vy);
			walkInDirection(e, vx, vy, c->cls->walkSpeed, c->cls->walkAcceleration, !c->cls->turnAnim[0]);
		}
		if (hasReachedSeekDestination(e))
			changeState(e, s, KRANG_FUSION_WAIT);
		break;
	}
}

static void krangStateFusionWait(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	KrangState* k = KR(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		startIdleMovement(e);
		if (e->hasSeekDestination) {
			c->obj.pos = (Vec3){ e->seekDestination[0], e->seekDestination[1], c->obj.pos.z };
			sceneInvalidate(s, &c->obj);
		}
		play(e, krangIdleAnim(e));
		break;
	case STEP_TICK:
		if (k->torso && ktIsReadyForFusion(k->torso))
			changeState(e, s, KRANG_FUSION);
		break;
	case STEP_DESTRUCTOR:
		setSeekDestination(e, false, 0, 0);
		break;
	}
}

static void krangStateFusion(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	KrangState* k = KR(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (k->torso)
			ktDoFusion(k->torso, s);
		play(e, "Tremorfusion");
		k->hasSplitUp = false;
		c->canBeHurt = false;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			if (isKO(e)) {
				changeState(e, s, KNOCKDOWN_KO_STATE);
			} else {
				changePattern(e, PATTERN_ROAM);
				B(e)->standardAttackCount = 0;
				changeState(e, s, ENEMY_IDLE);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// Krang's states and his overrides of BossHenchman's (true: handled)
static bool krangRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	KrangState* k = KR(e);
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK && B(e)->currentPattern == PATTERN_ROAM && k->hasSplitUp) {
			changeState(e, s, KRANG_SPLIT_UP_ROAM);
			return true;
		}
		bossStateIdle(e, s, step, dt);
		return true;
	case HENCH_ROAMING:
		if (step == STEP_TICK && k->hasSplitUp) {
			changeState(e, s, KRANG_SPLIT_UP_ROAM);
			return true;
		}
		henchStateRoaming(e, s, step, dt);
		return true;
	case HENCH_STANDARD_ATTACK:
		henchStateStandardAttack(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR && k->hasSplitUp)
			play(e, "Splitkick");
		else if (step == STEP_TICK && k->hasSplitUp && c->currentAttack && c->anim.finished) {
			c->wasStateInterrupted = false;
			onAttackEnd(e, s);
		}
		return true;
	case ENEMY_KO:
		bossStateKO(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			k->hideGaugeTimer = 2; // (then its HUD gauge hides: drawing)
			if (k->torso)
				sceneSetActive(s, &k->torso->c.obj, false);
		} else if (step == STEP_TICK && k->hideGaugeTimer > 0) {
			k->hideGaugeTimer -= dt;
			if (k->hideGaugeTimer <= 0) // (message 80, GaugeHide)
				B(e)->hudGaugeHidden = true;
		}
		return true;
	case KRANG_ROCKET_PUNCH:          krangStateRocketPunch(e, s, step, dt); return true;
	case KRANG_SPLIT_UP_START:        krangStateSplitUpStart(e, s, step, dt); return true;
	case KRANG_SPLIT_UP_ROAM:         krangStateSplitUpRoam(e, s, step, dt); return true;
	case KRANG_FUSION_GO_TO_POSITION: krangStateFusionGoToPosition(e, s, step, dt); return true;
	case KRANG_FUSION_WAIT:           krangStateFusionWait(e, s, step, dt); return true;
	case KRANG_FUSION:                krangStateFusion(e, s, step, dt); return true;
	}
	return false;
}

// ---- KrangTorso ----

// KrangTorso.Init / Reset: its roamer (around its owner's pacing area), out of play until Krang splits up
static void ktInit(Enemy* t)
{
	t->roamer = calloc(1, sizeof(LargeRoamer));
}

static void ktReset(Enemy* t, Scene* s)
{
	const LvlEnemyFields* f = F(t);
	Character* c = C(t);
	t->ktIsReadyToFuse = false;
	t->ktOrbitOrigin[0] = t->ktOrbitOrigin[1] = 0;
	t->ktOrbitDirection = false;
	t->ktOrbitAngle = t->ktOrbitRadius = 0;
	t->ktHoverTimer = 0;
	t->ktWantsToTornado = false;
	t->ktGrudgeHitCount = 0;
	t->ktDesiredHeightEnd = (float)f->ktFlyHeight;
	t->ktDesiredHeightTime = 0;
	t->ktWantsToFuse = false;
	SceneObject* o = sceneLevelObject(s, f->ktOwnerInstance);
	t->ktOwner = o && o->kind == OBJ_ENEMY ? (Enemy*)o : NULL;
	c->hurtOwner = t->ktOwner ? &t->ktOwner->c : NULL;
	sceneSetActive(s, &c->obj, false);
	LargeRoamer* r = t->roamer;
	r->retargetPlayerDelay = f->knRoamRetargetPlayerDelay;
	r->retargetSlotDelay = f->knRoamRetargetSlotDelay;
	r->retargetPositionDelay = f->knRoamRetargetPositionDelay;
	r->facePlayer = f->knShouldFacePlayerWhileRoaming;
	r->slotsToAcquire = SLOT_WAIT; // (LargeRoamer's own: the torso never changes it)
	if (t->ktOwner) {
		const Enemy* k = t->ktOwner;
		r->pacingArea = rectOffset(BD(k)->roamPacingArea, (int)k->c.obj.initialPos.x, (int)k->c.obj.initialPos.y);
	}
	roamerReset(r);
	t->currentAttackReach = charGetAttackReach(c, t->defaultAttack);
}

static int ktGrudgeHitCount(const Enemy* t)
{
	return t->ktOwner && !isEnraged(t->ktOwner) ? F(t)->ktGrudgeHitCountEnraged : F(t)->ktGrudgeHitCountNormal;
}
static bool ktIsGrudgeReactionAvailable(const Enemy* t) { return t->ktGrudgeHitCount >= ktGrudgeHitCount(t); }

// KrangTorso.IsCurrentlyArmored: also while its grudge is up
static bool ktIsArmoredExtra(const Enemy* t)
{
	return t->ktOwner && F(t)->ktArmoredWhenGrudgeAvailable && ktIsGrudgeReactionAvailable(t);
}

static void ktSetNewDesiredHeight(Enemy* t, float h)
{
	t->ktDesiredHeightEnd = h;
	t->ktDesiredHeightStart = t->c.obj.pos.z;
	t->ktDesiredHeightTime = 0;
	t->ktDesiredHeightDuration = 0.5f;
}

// KrangTorso.Tick (after EnemySpawn's): its hover (when not attacking), its height easing to where it wants to be
static void ktTick(Enemy* t, Scene* s, float dt)
{
	Character* c = C(t);
	// (its owner's flash: drawing only)
	if (!isKO(t) && !isInStateKnockdown(c) && !c->currentAttack && c->state != KT_TORNADO && c->state != KT_TORNADO_STOP) {
		c->animOffset = (Vec3){ 0, 0, (float)sin((double)(t->ktHoverTimer * 5.0f)) * 8.0f };
		t->ktHoverTimer += dt;
	}
	if (c->obj.pos.z != t->ktDesiredHeightEnd && t->ktDesiredHeightDuration > 0 && !charIsFrozen(c)) {
		float v = (t->ktDesiredHeightTime += dt / t->ktDesiredHeightDuration);
		c->obj.pos.z = easeInSine(t->ktDesiredHeightStart, t->ktDesiredHeightEnd, v < 0 ? 0 : v > 1 ? 1 : v);
		sceneInvalidate(s, &c->obj);
	}
}

// KrangTorso.ProcessAttackResult (after the rest): its hurts count toward its grudge
static void ktAfterProcessAttackResult(Enemy* t, const AttackResult* r)
{
	if (attackResultDidDamage(r))
		t->ktGrudgeHitCount++;
}

// KrangTorso.OnHurtEnd: its tornado when its grudge is up
static void ktOnHurtEnd(Enemy* t, Scene* s) { changeState(t, s, ktIsGrudgeReactionAvailable(t) ? KT_TORNADO : ENEMY_IDLE); }

// KrangTorso.OnAttackRecoveryStart: its beam's sweep stops
static void ktOnAttackRecoveryStart(Enemy* t)
{
	if (t->c.currentAttack == t->defaultAttack)
		t->c.maxSpeed = (Vec3){ 0, 0, t->c.maxSpeed.z };
}

// KrangTorso.HandleSeekMovement: to its destination, a little off to the side
static void ktHandleSeekMovement(Enemy* t, float* outX, float* outY)
{
	Character* c = C(t);
	*outX = *outY = 0;
	if (!t->hasSeekDestination || c->turningAround || !t->canMove)
		return;
	float vx = t->seekDestination[0] - pos(t).x, vy = t->seekDestination[1] - pos(t).y;
	float a = 0;
	if (vx != 0 || vy != 0) { // (ParisMath.Angle: 0..2pi)
		a = (float)atan2((double)vy, (double)vx);
		if (fabsf(a - 6.28318548f) < 1.401298e-45f)
			a = 0;
		if (a < 0)
			a = 6.28318548f + a;
	}
	float dx = (float)cos((double)(a + t->ktSeekAngleOffset)), dy = (float)sin((double)(a + t->ktSeekAngleOffset));
	if (fabsf(dx) < 1e-07f)
		dx = 0;
	if (fabsf(dy) < 1e-07f)
		dy = 0;
	moveInDirection(t, dx, dy, c->cls->walkSpeed * enemyMoveFactor(t), c->cls->walkAcceleration * enemyMoveFactor(t), shouldFaceSeekMovement(t) && !c->cls->turnAnim[0]);
	if (shouldFaceSeekMovement(t) && c->cls->turnAnim[0] && c->maxSpeed.x != 0) {
		int n = signi(c->maxSpeed.x);
		if (n != charHValue(c)) {
			charTurnToFacePosition(c, (Vec3){ pos(t).x + 1.0f * (float)n, pos(t).y, pos(t).z });
			charSetAnimationSpeed(c, 1);
		}
	}
	*outX = dx;
	*outY = dy;
}

// StartSplitUp: in play, out of Krang
static void ktStartSplitUp(Enemy* t, Scene* s)
{
	sceneSetActive(s, &t->c.obj, true);
	changeState(t, s, KT_SPLIT_UP);
}

static void ktGoToFusionPosition(Enemy* t, Scene* s)
{
	t->ktWantsToFuse = true;
	changeState(t, s, KT_FUSION_GO_TO_POSITION);
}

static void ktDoFusion(Enemy* t, Scene* s) { changeState(t, s, KT_FUSION); }

static void ktSetupTornado(Enemy* t, float x, float y, float angle, bool direction, float duration)
{
	t->ktOrbitOrigin[0] = x;
	t->ktOrbitOrigin[1] = y;
	t->ktOrbitAngle = angle;
	t->ktOrbitRadius = 0;
	t->ktOrbitDirection = direction;
	t->c.localTimer = duration;
}

// KrangTorso.StateAttackDefault: up to its beam's height, sweeping the floor ahead (its beam hazards at its beam's
// end, every so often) until it leaves the camera's bounds or its time's up
static void ktStateAttackDefault(Enemy* t, Scene* s, int step, float dt)
{
	Character* c = C(t);
	const LvlEnemyFields* f = F(t);
	switch (step) {
	case STEP_CONSTRUCTOR:
		ktSetNewDesiredHeight(t, (float)f->ktBeamAttackFlyHeight);
		c->maxSpeed = (Vec3){ f->ktBeamAttackMovementSpeed * (float)charHValue(c), 0, c->maxSpeed.z };
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = (float)f->ktBeamAttackDuration;
		break;
	case STEP_TICK:
		t->roamer->timer += dt;
		break;
	}
	stateAttackDefault(t, s, step, dt);
	switch (step) {
	case STEP_CONSTRUCTOR: // (facing its target now)
		c->maxSpeed = (Vec3){ f->ktBeamAttackMovementSpeed * (float)charHValue(c), 0, c->maxSpeed.z };
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		if (c->stateChanged || !c->currentAttack)
			break;
		if (animIs(t, c->currentAttack->animLoop)) {
			float ax = 0, ay = 0; // (its beam's first anchor, local)
			if (c->hasEquip && c->equip.set) {
				const TanmFrame* fr = &c->equip.set->frames[animatorFrame(&c->equip)];
				if (fr->anchorCount > 0) {
					ax = c->equip.set->anchors[fr->anchorFirst].x;
					ay = c->equip.set->anchors[fr->anchorFirst].y;
				}
			}
			Vec3 v = { pos(t).x + (c->obj.flipped ? -ax : ax), pos(t).y - 0.1f + 0.0f, pos(t).z - ay };
			Rect cb = sceneScreenZone(s); // (GetCollisionBounds; Contains: its point (X, Y), truncated)
			if (!rectContainsPoint(cb, (float)(int)v.x, (float)(int)v.y)) {
				c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
				play(t, c->currentAttack->animRecovery);
			}
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				SceneObject* h = sceneSpawnPooled(s, f->ktBeamHazardPool, v);
				if (h)
					h->flipped = c->obj.flipped;
				c->localTimer = f->ktBeamHazardSpawnDelay;
			}
		} else if (c->anim.finished && animIs(t, c->currentAttack->animRecovery)) {
			c->wasStateInterrupted = false;
			onAttackEnd(t, s);
		}
		break;
	}
	}
}

// KrangTorso.StateSeeking (after EnemySpawn's): a slant on its way, and still to start with
static void ktStateSeeking(Enemy* t, Scene* s, int step, float dt)
{
	Character* c = C(t);
	stateSeeking(t, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		const Range sp = F(t)->ktSeekMovementAngleSpread;
		float num = 3.14159265f / 180.0f * sceneRandomFloat(s, "KrangTorso.StateSeeking", sp.min, sp.max);
		int num2 = !(sceneRandomDouble(s, "KrangTorso.StateSeeking") < 0.5) ? 1 : -1;
		t->ktSeekAngleOffset = num * (float)num2;
		charResetSpeed(c);
		if (!c->turningAround)
			play(t, getIdleAnim(c));
	} else if (step == STEP_DESTRUCTOR) {
		charResetSpeed(c);
	}
}

static void ktStateRoaming(Enemy* t, Scene* s, int step, float dt)
{
	Character* c = C(t);
	LargeRoamer* r = t->roamer;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startIdleMovement(t);
		roamerStartRoaming(t, s);
		t->ktIsReadyToFuse = true;
		break;
	case STEP_TICK:
		if (t->ktWantsToTornado || ktIsGrudgeReactionAvailable(t)) {
			changeState(t, s, KT_TORNADO);
			break;
		}
		if (isReadyToAttack(t)) {
			updateTarget(t, s);
			if (t->target) {
				enemyAcquireSlot(t, s, getClosestSlot(t, s, SLOT_ATTACK, NULL));
				r->retargetPositionTimer = 0; // (ResetRoamingTargetPosition)
				t->currentAttackReach = charGetAttackReach(c, t->defaultAttack);
			}
		}
		if (tryStartAttack(t, false) && t->slot) {
			changeState(t, s, ENEMY_ATTACK_DEFAULT);
			break;
		}
		if (r->attackReady && t->target && t->slot) {
			Vec3 v = slotPosition(t->slot, s, t);
			if (isTargetInAttackRange(t, v.x, v.y)) {
				setSeekDestination(t, false, 0, 0);
				changeState(t, s, ENEMY_ATTACK_DEFAULT);
				break;
			}
		}
		r->timer += dt;
		roamerUpdateRoaming(t, s, dt, c->cls->walkSpeed * enemyMoveFactor(t), c->cls->walkAcceleration * enemyMoveFactor(t));
		if (t->hasSeekDestination && t->target) {
			float n = dist2(pos(t).x, pos(t).y, t->target->c.obj.pos.x, t->target->c.obj.pos.y);
			if (F(t)->alwaysFaceTargetDist < 0 || n < t->alwaysFaceTargetDistSqr)
				charTurnToFace(c, &t->target->c.obj);
		}
		break;
	case STEP_DESTRUCTOR:
		stopWalk(t); // (StopRoaming)
		t->ktIsReadyToFuse = false;
		break;
	}
}

static void ktStateSplitUp(Enemy* t, Scene* s, int step, float dt)
{
	Character* c = C(t);
	const LvlEnemyFields* f = F(t);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charSetBodyEnabled(c, s, true);
		c->shadowVisible = true; // (HasShadow)
		play(t, "Splitfloat");
		const Enemy* k = t->ktOwner;
		if (k) {
			c->obj.pos = (Vec3){ k->c.obj.pos.x, k->c.obj.pos.y, f->ktSplitUpInitialOffsetZ };
			sceneInvalidate(s, &c->obj);
		}
		ktSetNewDesiredHeight(t, f->ktSplitUpInitialOffsetZ);
		if (k)
			charSetFlipped(c, k->c.obj.flipped);
		t->ktIsReadyToFuse = false;
		c->localTimer = f->ktTornadoStartDelay;
		t->ktWantsToTornado = true;
		c->collisionMask |= COL_CAMERA;
		break;
	}
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(t, s, KT_TORNADO);
		break;
	}
}

// KrangTorso.StateTornado: spinning in a widening orbit around where it started, hitting everyone about
static void ktStateTornado(Enemy* t, Scene* s, int step, float dt)
{
	Character* c = C(t);
	const LvlEnemyFields* f = F(t);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float angle = (float)(sceneRandomDouble(s, "KrangTorso.StateTornado") * 3.141592653589793 * 2.0); // (in order)
		float duration = sceneRandomFloat(s, "KrangTorso.StateTornado", f->ktTornadoDuration.min, f->ktTornadoDuration.max);
		ktSetupTornado(t, pos(t).x, pos(t).y, angle, !t->ktOrbitDirection, duration);
		play(t, "Tornadobegin");
		ktSetNewDesiredHeight(t, (float)f->ktTornadoAttackFlyHeight);
		c->canBePushedBack = false;
		t->ktWantsToTornado = false;
		t->ktGrudgeHitCount = 0;
		c->hasArmor = true;
		break;
	}
	case STEP_TICK: {
		if (charIsFrozen(c))
			break;
		t->ktOrbitRadius = fminf(t->ktOrbitRadius + f->ktTornadoOrbitRadiusGrowthSpeed * dt, f->ktTornadoOrbitMaxRadius);
		t->ktOrbitAngle += 3.14159265f / 180.0f * f->ktTornadoOrbitAngularSpeed * (float)(!t->ktOrbitDirection ? 1 : -1) * dt;
		float ax = (float)cos((double)t->ktOrbitAngle), ay = (float)sin((double)t->ktOrbitAngle);
		if (fabsf(ax) < 1e-07f)
			ax = 0;
		if (fabsf(ay) < 1e-07f)
			ay = 0;
		float vx = t->ktOrbitOrigin[0] + ax * t->ktOrbitRadius - pos(t).x;
		float vy = t->ktOrbitOrigin[1] + ay * t->ktOrbitRadius - pos(t).y;
		if (dt > 0) {
			float k = 1.0f / dt; // (Vector2 / float)
			c->speed = (Vec3){ vx * k, vy * k, c->speed.z };
			c->accel = (Vec3){ fabsf(vx) * k, fabsf(vy) * k, c->accel.z };
		}
		if (c->anim.finished) {
			if (animIs(t, "Tornadobegin")) {
				c->currentAttack = t->specialAttack; // (StartAttack: its tornado)
				startAttack(t, s);
			} else if (c->currentAttackDamage.valid) {
				damageInfoRefresh(&c->currentAttackDamage, false);
			}
		}
		if (c->attackState != ATTACK_NONE)
			charUpdateAttack(c, s, dt, HOMING_NORMAL);
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(t, s, KT_TORNADO_STOP);
		break;
	}
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, false);
		c->canBePushedBack = true;
		c->hasArmor = false;
		break;
	}
}

static void ktStateTornadoStop(Enemy* t, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(t);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(t, "Tornadoend");
		c->canBePushedBack = false;
		ktSetNewDesiredHeight(t, (float)F(t)->ktBeamAttackFlyHeight);
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			t->roamer->timer = 0; // (PreStart)
			t->roamer->attackReady = true;
			changeState(t, s, ENEMY_ROAMING);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBePushedBack = true;
		break;
	}
}

static void ktStateFusionGoToPosition(Enemy* t, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(t);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float cx = 0, cy = 0;
		if (t->ktOwner)
			attackPositionCenter(t->ktOwner, &cx, &cy);
		setSeekDestination(t, true, cx, cy);
		ktSetNewDesiredHeight(t, (float)F(t)->ktFlyHeight);
		t->ktIsReadyToFuse = true;
		c->hasArmor = true;
		break;
	}
	case STEP_TICK:
		if (t->hasSeekDestination) {
			float vx = t->seekDestination[0] - pos(t).x, vy = t->seekDestination[1] - pos(t).y;
			normalize(&vx, &vy);
			walkInDirection(t, vx, vy, c->cls->walkSpeed, c->cls->walkAcceleration, !c->cls->turnAnim[0]);
		}
		if (hasReachedSeekDestination(t))
			changeState(t, s, KT_FUSION_WAIT);
		break;
	case STEP_DESTRUCTOR:
		t->ktIsReadyToFuse = false;
		c->hasArmor = false;
		break;
	}
}

static void ktStateFusionWait(Enemy* t, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(t);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		if (t->hasSeekDestination) {
			c->obj.pos = (Vec3){ t->seekDestination[0], t->seekDestination[1], c->obj.pos.z };
			sceneInvalidate(s, &c->obj);
		}
		t->ktIsReadyToFuse = true;
		c->hasArmor = true;
		break;
	case STEP_DESTRUCTOR:
		setSeekDestination(t, false, 0, 0);
		t->ktIsReadyToFuse = false;
		c->hasArmor = false;
		break;
	}
}

// KrangTorso's states (true: handled)
static bool ktRunState(Enemy* t, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK) {
			if (t->ktWantsToFuse)
				ktGoToFusionPosition(t, s);
			else
				changeState(t, s, ENEMY_ROAMING);
			return true;
		}
		stateIdle(t, s, step, dt);
		return true;
	case ENEMY_ROAMING:            ktStateRoaming(t, s, step, dt); return true;
	case ENEMY_SEEKING:            ktStateSeeking(t, s, step, dt); return true;
	case ENEMY_ATTACK_DEFAULT:     ktStateAttackDefault(t, s, step, dt); return true;
	case KT_SPLIT_UP:              ktStateSplitUp(t, s, step, dt); return true;
	case KT_TORNADO:               ktStateTornado(t, s, step, dt); return true;
	case KT_TORNADO_STOP:          ktStateTornadoStop(t, s, step, dt); return true;
	case KT_FUSION_GO_TO_POSITION: ktStateFusionGoToPosition(t, s, step, dt); return true;
	case KT_FUSION_WAIT:           ktStateFusionWait(t, s, step, dt); return true;
	case KT_FUSION:
		if (step == STEP_CONSTRUCTOR) {
			sceneSetActive(s, &t->c.obj, false);
			t->ktWantsToFuse = false;
		}
		return true;
	}
	return false;
}

// Its owner beaten by one of its hurts: both flash
static void ktOwnerHurt(Enemy* t)
{
	if (t->ktOwner && isKO(t->ktOwner)) {
		startEnemyDeathFlash(t);
		startEnemyDeathFlash(t->ktOwner);
	}
}
