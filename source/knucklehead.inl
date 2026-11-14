// Knucklehead: a Foot pilot in a walker that drops in from above, stomps, roams with a LargeRoamer (as a henchman
// does), climbs back up and drops again; knocked out, its pilot falls out. Included at the end of enemy.c (after
// boss.inl: its roamer's).

enum { KNUCKLEHEAD_DROP_WARNING = 40, KNUCKLEHEAD_DROP_DESCENDING, KNUCKLEHEAD_DROP_STOMP, KNUCKLEHEAD_DROP_ASCENDING_START,
       KNUCKLEHEAD_DROP_ASCENDING };


// Knucklehead.Init: its roamer, set up around where it starts
static void knuckleheadInit(Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	e->roamer = calloc(1, sizeof(LargeRoamer));
	LargeRoamer* r = e->roamer;
	r->slotsToAcquire = SLOT_WAIT;
	r->retargetPlayerDelay = f->knRoamRetargetPlayerDelay;
	r->retargetSlotDelay = f->knRoamRetargetSlotDelay;
	r->retargetPositionDelay = f->knRoamRetargetPositionDelay;
	r->pacingArea = rectOffset(f->knRoamPacingArea, (int)e->c.obj.initialPos.x, (int)e->c.obj.initialPos.y);
	r->facePlayer = f->knShouldFacePlayerWhileRoaming;
}

// Knucklehead.Reset (after EnemySpawn's): hidden, without a body, until it drops in
static void knuckleheadReset(Enemy* e, Scene* s)
{
	Character* c = C(e);
	e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
	e->hasQuickMeleeReach = false;
	roamerReset(e->roamer);
	e->dropCounter = 0;
	charResetSpeed(c);
	charSetBodyEnabled(c, s, false);
	charStopAnimation(c);
	c->shadowVisible = false; // (HasShadow = false)
}

// Knucklehead.RenderShadow (drawing): in its drop's warning, descent and rise its shadow lies at its floor (full size,
// no height); warning of a drop and rising, the shadow's frame is Dropactive's (_shadow.OverrideAnimationID). False if
// it isn't a Knucklehead.
bool enemyKnuckleheadShadow(const Enemy* e, bool* pinned, int* overrideAnim)
{
	if (!isKnucklehead(e))
		return false;
	uint8_t st = e->c.state;
	*pinned = st == KNUCKLEHEAD_DROP_WARNING || st == KNUCKLEHEAD_DROP_DESCENDING || st == KNUCKLEHEAD_DROP_ASCENDING;
	*overrideAnim = (st == KNUCKLEHEAD_DROP_WARNING || st == KNUCKLEHEAD_DROP_ASCENDING) && e->c.anim.set
	                    ? animFind(e->c.anim.set, "Dropactive") : -1;
	return true;
}

// Knucklehead.GetVisibilityZone: where it'll land (its height off the floor taken out); stopped, only its spot
static Rect knuckleheadVisibilityZone(const Character* c, Rect r)
{
	if (!c->obj.active)
		return r;
	if (!c->anim.paused || charIsFrozen(c))
		return (Rect){ r.x, r.y + (int)(c->obj.pos.z - c->floorHeight), r.w, r.h };
	return (Rect){ (int)c->obj.pos.x, (int)(c->obj.pos.y - c->obj.pos.z), 1, 1 };
}

// Knucklehead.SpawnPilot: its pilot (a FootMotorcycleRider out of its pool, already beaten) where the walker's first
// anchor is
static void knuckleheadSpawnPilot(Enemy* e, Scene* s)
{
	Character* c = C(e);
	float ax = 0, ay = 0;
	if (c->hasEquip && c->equip.set) {
		const TanmFrame* fr = &c->equip.set->frames[animatorFrame(&c->equip)];
		if (fr->anchorCount > 0) { // GetAnchorPoint(0, global: false)
			const TanmAnchor* an = &c->equip.set->anchors[fr->anchorFirst];
			ax = (float)an->x;
			ay = (float)an->y;
		}
	}
	Vec3 at = { pos(e).x + ax * (float)charHValue(c), pos(e).y, pos(e).z - ay };
	SceneObject* o = sceneSpawnPooled(s, F(e)->pilotPool, at);
	if (o && o->kind == OBJ_ENEMY) {
		Enemy* r = (Enemy*)o;
		riderSetup(r, s, c->obj.flipped);
		C(r)->hp = 0;
	}
}

static void knuckleheadStatePending(Enemy* e, Scene* s, int step)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charSetBodyEnabled(c, s, false);
		charStopAnimation(c);
		c->shadowVisible = false;
		setTarget(e, s, NULL);
		break;
	case STEP_TICK:
		e->dropCounter = 0;
		changeState(e, s, KNUCKLEHEAD_DROP_WARNING);
		break;
	case STEP_DESTRUCTOR:
		c->shadowVisible = true; // (HasShadow = true)
		break;
	}
}

static void knuckleheadStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	LargeRoamer* r = e->roamer;
	switch (step) {
	case STEP_CONSTRUCTOR:
		startIdleMovement(e);
		roamerStartRoaming(e, s);
		break;
	case STEP_TICK:
		if (isReadyToAttack(e)) {
			updateTarget(e, s);
			if (e->target) {
				enemyAcquireSlot(e, s, getClosestSlot(e, s, SLOT_ATTACK, NULL));
				r->retargetPositionTimer = 0; // ResetRoamingTargetPosition
				e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
			}
		}
		if (tryStartAttack(e, false)) {
			changeState(e, s, ENEMY_ATTACK_DEFAULT);
			break;
		}
		if (r->attackReady && e->target && e->slot) {
			Vec3 v = slotPosition(e->slot, s, e);
			if (isTargetInAttackRange(e, v.x, v.y)) {
				setSeekDestination(e, false, 0, 0);
				changeState(e, s, ENEMY_ATTACK_DEFAULT);
				break;
			}
		}
		r->timer += dt;
		if (r->timer > F(e)->roamDuration) {
			e->dropCounter = 0;
			changeState(e, s, KNUCKLEHEAD_DROP_ASCENDING_START);
			break;
		}
		roamerUpdateRoaming(e, s, dt, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e));
		if (e->hasSeekDestination && e->target) {
			float n = dist2(pos(e).x, pos(e).y, e->target->c.obj.pos.x, e->target->c.obj.pos.y);
			if (F(e)->alwaysFaceTargetDist < 0 || n < e->alwaysFaceTargetDistSqr)
				charTurnToFace(c, &e->target->c.obj);
		}
		break;
	case STEP_DESTRUCTOR:
		stopWalk(e); // (StopRoaming)
		break;
	}
}

static void knuckleheadStateDropWarning(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		Rect a = rectOffset(f->knRoamPacingArea, (int)c->obj.initialPos.x, (int)c->obj.initialPos.y);
		float x = (float)sceneRandomInt(s, "Knucklehead.StateDropWarning", a.x, a.x + a.w);
		float y = (float)sceneRandomInt(s, "Knucklehead.StateDropWarning", a.y, a.y + a.h);
		c->obj.pos = (Vec3){ x, y, c->obj.pos.z + f->dropInitialHeight };
		sceneInvalidate(s, &c->obj);
		charResetSpeed(c);
		charSetBodyEnabled(c, s, false);
		charStopAnimation(c);
		charUpdateVisibility(c, s); // (RecomputeVisibleAudibleOnScreen)
		c->canBeHurt = false;
		c->localTimer = f->dropWarningDuration;
		break;
	}
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, KNUCKLEHEAD_DROP_DESCENDING);
		break;
	case STEP_DESTRUCTOR:
		charSetBodyEnabled(c, s, true);
		c->canBeHurt = true;
		break;
	}
}

static void knuckleheadStateDropDescending(Enemy* e, Scene* s, int step)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, -f->dropInitialSpeed };
		c->accel = (Vec3){ 0, 0, f->dropAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, -f->dropMaxSpeed };
		play(e, "Dropactive");
		c->canBeHurt = false;
		break;
	case STEP_POSTTICK:
		if (isOnGround(e))
			changeState(e, s, KNUCKLEHEAD_DROP_STOMP);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void knuckleheadStateDropStomp(Enemy* e, Scene* s, int step)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->specialAttack; // (its drop attack)
		startAttack(e, s);
		c->hasAttackLoopTimer = false;
		charResetSpeed(c);
		play(e, "Dropimpact");
		e->dropCounter++;
		break;
	case STEP_TICK:
		if (!c->anim.finished)
			break;
		if (animIs(e, "Dropimpact")) {
			if (e->dropCounter < F(e)->dropCount)
				changeState(e, s, KNUCKLEHEAD_DROP_ASCENDING_START);
			else
				play(e, "Dropend");
		} else if (animIs(e, "Dropend")) {
			e->roamer->timer = 0; // PreStart
			e->roamer->attackReady = true;
			changeState(e, s, ENEMY_ROAMING);
		}
		break;
	}
}

static void knuckleheadStateDropAscendingStart(Enemy* e, Scene* s, int step)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		play(e, "Ascendstart");
		c->canBeHurt = true;
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, KNUCKLEHEAD_DROP_ASCENDING);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void knuckleheadStateDropAscending(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Ascendactive");
		c->canBeHurt = true;
		c->localTimer = 0;
		break;
	case STEP_TICK:
		if (c->localTimer == 0 && c->anim.finished) {
			c->localTimer = F(e)->dropRepeatDelay;
			c->shadowVisible = false;
		}
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, KNUCKLEHEAD_DROP_WARNING);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// Knucklehead's states and its overrides of EnemySpawn's (true: handled)
static bool knuckleheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE: // (at once to roaming)
		if (step == STEP_TICK) {
			changeState(e, s, ENEMY_ROAMING);
			return true;
		}
		return false;
	case ENEMY_PENDING:
		knuckleheadStatePending(e, s, step);
		return true;
	case ENEMY_ROAMING:
		knuckleheadStateRoaming(e, s, step, dt);
		return true;
	case ENEMY_SEEKING:
		stateSeeking(e, s, step, dt);
		if (step == STEP_TICK) {
			e->roamer->timer += dt;
			if (e->roamer->timer > F(e)->roamDuration) {
				e->dropCounter = 0;
				changeState(e, s, KNUCKLEHEAD_DROP_ASCENDING_START);
			}
		}
		return true;
	case ENEMY_ATTACK_DEFAULT:
		stateAttackDefault(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = F(e)->stompAttackLoopDuration;
		} else if (step == STEP_TICK) {
			e->roamer->timer += dt;
		}
		return true;
	case ENEMY_KO:
		stateKO(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR && F(e)->pilotPool >= 0)
			knuckleheadSpawnPilot(e, s);
		return true;
	case KNUCKLEHEAD_DROP_WARNING:
		knuckleheadStateDropWarning(e, s, step, dt);
		return true;
	case KNUCKLEHEAD_DROP_DESCENDING:
		knuckleheadStateDropDescending(e, s, step);
		return true;
	case KNUCKLEHEAD_DROP_STOMP:
		knuckleheadStateDropStomp(e, s, step);
		return true;
	case KNUCKLEHEAD_DROP_ASCENDING_START:
		knuckleheadStateDropAscendingStart(e, s, step);
		return true;
	case KNUCKLEHEAD_DROP_ASCENDING:
		knuckleheadStateDropAscending(e, s, step, dt);
		return true;
	}
	return false;
}
