// PizzaMonster (a JumperGrabber, the fourteenth stage's): it waits under the ground, comes up near its target
// (its ground animator, through which it appears and disappears) and leaps at it to bite and hang on; landing, it
// sinks back into the ground. Hit in the air, it's dazed a moment. Included at the end of enemy.c (after jumper.inl).

enum { PM_STUNNED = 42, PM_STRETCHED_MELEE_ATTACK, PM_DISAPPEAR_IN_GROUND };
enum { PM_JUMP_NONE, PM_JUMP_FROM_IDLE, PM_JUMP_FROM_GROUND };

static bool isPizzaMonster(const Enemy* e) { return F(e)->kind == ENEMY_PIZZA_MONSTER; }
// JumperGrabber's own behavior (the Mouser family's and the pizza monster's)
static bool isJumperGrabber(const Enemy* e) { return isMouserFamily(e) || isPizzaMonster(e); }

static const AttackStats* pmStretchedAttack(const Enemy* e) { return e->specialAttack; }
static const AttackStats* pmGrabAttack(const Enemy* e) { return e->specialAttack2; }

// (ToggleShadow, StopAnimation, CanBeHurt false: down in the ground)
static void pmHide(Enemy* e)
{
	charStopAnimation(&e->c);
	e->c.shadowVisible = false;
	e->c.canBeHurt = false;
}

// PlayGroundInOutTransitionAnimation: its ground animator where it is, facing its way (replayed if it's that one)
static void pmPlayGround(Enemy* e, const char* anim)
{
	Animator* g = &e->pmGround;
	e->pmGroundFlipped = e->c.obj.flipped;
	e->pmGroundPos = (Vec3){ pos(e).x + e->c.animOffset.x, pos(e).y + e->c.animOffset.y, pos(e).z + e->c.animOffset.z };
	int i = animFind(g->set, anim);
	if (i >= 0 && g->anim == i)
		animatorReplay(g);
	else
		animatorPlay(g, anim, false, 1);
}

// PizzaMonster.Reset (after JumperGrabber's): down in the ground, its ground animator stopped
static void pmReset(Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	e->defaultAttack = e->meleeAttack; // (JumperGrabber.Reset)
	e->currentAttackReach = charGetAttackReach(&e->c, e->meleeAttack);
	e->attackDistSqr = (Range){ f->attackDistance.min * f->attackDistance.min, f->attackDistance.max * f->attackDistance.max };
	e->attackBiteDistSqr = f->attackBiteDistance * f->attackBiteDistance;
	animatorReset(&e->pmGround);
	animatorStop(&e->pmGround);
	e->shouldTryToAttackAtSeekDestination = false;
	e->pmStunned = false;
	pmHide(e);
	e->currentAttackReach = (Rect){ 0, 0, (int)f->attackDistance.max, 1 };
}

// PizzaMonster.Tick: its ground animator first (EnemyTick's start), then JumperGrabber's; a finished ground
// animation goes
static void pmTickBefore(Enemy* e, float dt) { animatorTick(&e->pmGround, dt); }

static void pmTick(Enemy* e, Scene* s)
{
	Character* c = C(e);
	if (isFullyOnScreen(e, s)) // (JumperGrabber.Tick)
		c->collisionMask |= COL_CAMERA;
	if (e->pmGround.visible && e->pmGround.finished)
		e->pmGround.visible = false;
}

// PizzaMonster.TryStartAttack: ready, its target and slot, on the ground (no distance)
static bool pmTryStartAttack(Enemy* e, bool priority)
{
	if (isReadyToAttack(e) && e->target && e->slot && isOnGround(e)) {
		if (needsTokenToAttack(e))
			return requestSlotToken(e, priority);
		return true;
	}
	return false;
}

// PizzaMonster.JumpToTarget: out of the ground at its target, its jump worked out as the jumper's
static void pmJumpToTarget(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	play(e, f->jumpUpAnim);
	c->shadowVisible = !e->hasShadowOff; // (ToggleShadow(HasShadow))
	c->canBeHurt = true;
	c->canDoDamage = true;
	charFace(c, e->targetJumpAttackPos);
	Vec3 p = pos(e);
	float vx = e->targetJumpAttackPos.x - p.x, vy = e->targetJumpAttackPos.y - p.y, z = e->targetJumpAttackPos.z - p.z;
	float num = sqrtf(vx * vx + vy * vy);
	float nx = vx, ny = vy;
	normalize(&nx, &ny);
	if (fabsf(num) > 0.01f) {
		float a = (float)atan(z / num);
		float t = (float)(fabs((double)num * cos(a)) / (double)f->attackDistanceToTimeRatio[0] +
		                  fabs((double)z * sin(a)) / (double)f->attackDistanceToTimeRatio[1]);
		if (t > 0) {
			float sp = num / t;
			float vz = (z - c->cls->gravityAcceleration * 0.5f * t * t) / t;
			float lo = f->attackDistanceToTimeRatio[1] / 1.5f, hi = f->attackDistanceToTimeRatio[1] * 2.0f;
			vz = vz < lo ? lo : vz > hi ? hi : vz;
			c->speed = (Vec3){ nx * sp, ny * sp, vz };
			c->maxSpeed = (Vec3){ nx * sp, ny * sp, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
			return;
		}
	}
	onAttackEnd(e, s);
}

// PizzaMonster.AnimationMessageReceived "Appear" (its ground animator's too): up at its target
static void pmOnAnimationEvent(Enemy* e, Scene* s, const char* event)
{
	if (!strcmp(event, "Appear") && e->c.state != JUMPER_BITE_GRAB)
		pmJumpToTarget(e, s);
}

// PizzaMonster.ProcessAttackResult (before the rest): hit, it lets its target go (and is dazed if it was airborne)
static void pmProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r)
{
	if (r->result == RESULT_UNAFFECTED)
		return;
	if (e->target)
		ringReleaseToken(ring(e->target), e, true);
	enemyReleaseCurrentSlot(e, s);
	if (e->c.state != JUMPER_BITE_GRAB)
		setTarget(e, s, NULL);
	e->pmStunned = !isOnGround(e);
}

// Message 115 (its own, on landing): into the ground
static void pmOnLanded(Enemy* e, Scene* s)
{
	uint8_t st = e->c.state;
	if (st == ENEMY_ATTACK_DEFAULT || st == PM_STRETCHED_MELEE_ATTACK || st == JUMPER_BITE_GRAB_RECOVERY)
		changeState(e, s, PM_DISAPPEAR_IN_GROUND);
}

// PizzaMonster.OnHurtEnd: dazed, or back into the ground
static void pmOnHurtEnd(Enemy* e, Scene* s) { changeState(e, s, e->pmStunned ? PM_STUNNED : PM_DISAPPEAR_IN_GROUND); }

// PizzaMonster.OnAttackEnd (its stretched attack's: another attack right away, or into the ground)
static bool pmOnAttackEnd(Enemy* e, Scene* s)
{
	if (e->c.currentAttack != pmStretchedAttack(e))
		return false;
	updateTarget(e, s);
	e->combatRingUpdateTimer = 0;
	checkCombatRingSlot(e, s, 0);
	if (e->target && pmTryStartAttack(e, true)) {
		play(e, e->c.cls->idleAnim);
		selectDefaultAttackState(e, s);
	} else {
		changeState(e, s, PM_DISAPPEAR_IN_GROUND);
	}
	return true;
}

// PizzaMonster.PrepareToJump / SetupJump: from idle (its leap), or from the ground (its ground animation, which
// brings it up)
static void pmPrepareToJump(Enemy* e, Scene* s)
{
	(void)s;
	Character* c = C(e);
	if (!e->target)
		e->targetJumpAttackPos = (Vec3){ pos(e).x + (!c->obj.flipped ? 64.0f : -64.0f), pos(e).y, pos(e).z + 64.0f };
	else
		e->targetJumpAttackPos = (Vec3){ e->target->c.obj.pos.x, e->target->c.obj.pos.y, e->target->c.obj.pos.z + 64.0f };
	if (c->anim.visible && animIs(e, getIdleAnim(c))) {
		play(e, "Leapidlestart");
		c->shadowVisible = !e->hasShadowOff;
	} else if (!c->anim.visible && !e->pmGround.visible) {
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		pmPlayGround(e, "Leapgroundstart");
	}
}

static void pmStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	if (step == STEP_TICK) {
		if (e->pmStunned) {
			changeState(e, s, PM_STUNNED);
			return;
		}
		for (int k = 0; k < 2; k++) { // (PizzaMonster's, then JumperGrabber's)
			if (!e->slot)
				checkCombatRingSlot(e, s, dt);
			if (e->slot) {
				changeState(e, s, ENEMY_SEEKING);
				return;
			}
		}
	}
	stateIdle(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		if (!e->pmStunned && c->anim.visible && !e->pmGround.visible)
			pmHide(e);
	} else if (step == STEP_DESTRUCTOR) {
		c->canBeHurt = true;
	}
}

static void pmStatePending(Enemy* e, Scene* s, int step, float dt)
{
	statePending(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR)
		pmHide(e);
	else if (step == STEP_DESTRUCTOR)
		e->c.canBeHurt = true;
}

static void pmStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	switch (step) {
	case STEP_CONSTRUCTOR:
		pmHide(e);
		break;
	case STEP_TICK:
		if (!e->target)
			updateTarget(e, s);
		checkCombatRingSlot(e, s, dt);
		if (e->slot)
			changeState(e, s, ENEMY_SEEKING);
		break;
	case STEP_DESTRUCTOR:
		e->c.canBeHurt = true;
		break;
	}
}

// PizzaMonster.StateSeeking: under the ground to its slot (at walking speed), up to attack once it's had the time
static void pmStateSeeking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		pmHide(e);
		e->pmTimeSpentSeeking = 0;
		break;
	case STEP_TICK:
		e->pmTimeSpentSeeking += dt;
		checkCombatRingSlot(e, s, dt);
		if (!e->slot) {
			changeState(e, s, ENEMY_ROAMING);
			break;
		}
		{
			Vec3 v = slotPosition(e->slot, s, e);
			setSeekDestination(e, true, v.x, v.y);
			float dx = pos(e).x - v.x, dy = pos(e).y - v.y;
			if ((float)sqrt((double)(dx * dx + dy * dy)) < c->cls->walkSpeed * e->pmTimeSpentSeeking && pmTryStartAttack(e, true)) {
				uint16_t flags = 0; // (TeleportTo: there, at the floor where it is)
				c->obj.pos = (Vec3){ v.x, v.y, (float)physicsHeightAt(s->map, pos(e).x, pos(e).y, &flags) };
				sceneInvalidate(s, &c->obj);
				charRepositionOutsideWalls(c, s);
				selectDefaultAttackState(e, s);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// PizzaMonster.StateAttackDefault: up and at its target, biting on the way; landing, back into the ground
static void pmStateAttackDefault(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->defaultAttack;
		pmPrepareToJump(e, s);
		startAttack(e, s);
		c->hasAttackLoopTimer = false;
		c->canBeHurt = c->anim.visible;
		c->canDoDamage = c->anim.visible;
		break;
	case STEP_TICK:
		if (!c->anim.visible)
			break;
		if (animIs(e, f->jumpUpAnim) && c->speed.z < f->jumpPeakRequiredSpeed)
			play(e, f->jumpPeakAnim);
		else if (animIs(e, f->jumpPeakAnim) && c->anim.finished)
			play(e, f->jumpFallAnim);
		else if (animIs(e, "Leapidlestart") && c->anim.finished)
			pmJumpToTarget(e, s);
		if (isOnGround(e) && c->speed.z <= 0 && !animIs(e, c->cls->idleAnim) && !animIs(e, "Leapidlestart") &&
		    !e->pmGround.visible && e->target)
			pmOnLanded(e, s); // (message 115 to itself)
		break;
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, false);
		animatorStop(&e->pmGround);
		c->canBeHurt = true;
		c->canDoDamage = true;
		break;
	}
}

// PizzaMonster.StateBiteGrab: on its victim (the player's pizza monster bite), level with it
static void pmStateBiteGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	Player* t = e->target;
	switch (step) {
	case STEP_CONSTRUCTOR:
		resetSpeed(c);
		c->currentAttack = pmGrabAttack(e);
		play(e, c->currentAttack->animLoop);
		if (t) {
			playerStartPizzaMonsterBiteGrab(t, e, c->currentAttack, F(e)->biteGrabDamageDelay, F(e)->biteGrabDamageRepetitions);
			c->obj.pos = (Vec3){ t->c.obj.pos.x, t->c.obj.pos.y + c->cls->grabVictimOffset[1], t->c.obj.pos.z };
		}
		c->wasStateInterrupted = true;
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted && t)
			playerInterruptPizzaMonsterBiteGrab(t);
		if (e->target)
			playerStartGrabRecovery(e->target);
		setTarget(e, s, NULL);
		e->isBiteGrabImmediateFromSpawn = false;
		charRepositionOutsideWalls(c, s);
		break;
	}
}

// PizzaMonster.StateBiteGrabRecovery: JumperGrabber's hop off (the other way), into the ground on landing
static void pmStateBiteGrabRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		moveInDirection(e, (float)charHValue(c), 0, c->cls->walkSpeed, 0, false);
		c->speed.z = F(e)->jumpVerticalSpeed;
		play(e, F(e)->grabRecoveryAnim);
		c->maxSpeed.x = -c->maxSpeed.x; // (PizzaMonster's, after)
		break;
	case STEP_TICK:
		if (isOnGround(e))
			changeState(e, s, PM_DISAPPEAR_IN_GROUND);
		break;
	}
}

static void pmStateStunned(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		play(e, "Dazed");
		c->shadowVisible = !e->hasShadowOff;
		c->localTimer = F(e)->stunnedDuration;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, PM_STRETCHED_MELEE_ATTACK);
		break;
	case STEP_DESTRUCTOR:
		e->pmStunned = false;
		break;
	}
}

static void pmStateStretchedMeleeAttack(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR)
		e->c.currentAttack = pmStretchedAttack(e);
	baseStateAttack(e, s, step, dt);
}

// PizzaMonster.StateDisappearInGround: its ground animation down, then off seeking again
static void pmStateDisappearInGround(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		pmHide(e);
		pmPlayGround(e, "Leapgroundend");
		break;
	case STEP_TICK:
		if (e->pmGround.finished && !strcmp(animatorName(&e->pmGround), "Leapgroundend"))
			changeState(e, s, ENEMY_SEEKING);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		e->pmGround.visible = false;
		charStopAnimation(c);
		c->shadowVisible = false;
		break;
	}
}

static bool pmRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:                 pmStateIdle(e, s, step, dt); return true;
	case ENEMY_PENDING:              pmStatePending(e, s, step, dt); return true;
	case ENEMY_ROAMING:              pmStateRoaming(e, s, step, dt); return true;
	case ENEMY_SEEKING:              pmStateSeeking(e, s, step, dt); return true;
	case ENEMY_ATTACK_DEFAULT:       pmStateAttackDefault(e, s, step, dt); return true;
	case JUMPER_BITE_GRAB:           pmStateBiteGrab(e, s, step, dt); return true;
	case JUMPER_BITE_GRAB_RECOVERY:  pmStateBiteGrabRecovery(e, s, step, dt); return true;
	case PM_STUNNED:                 pmStateStunned(e, s, step, dt); return true;
	case PM_STRETCHED_MELEE_ATTACK:  pmStateStretchedMeleeAttack(e, s, step, dt); return true;
	case PM_DISAPPEAR_IN_GROUND:     pmStateDisappearInGround(e, s, step, dt); return true;
	}
	return false;
}

// For drawing: its ground animator, while it shows (where it last placed it)
const Animator* enemyPizzaMonsterGround(const Enemy* e, bool* flipped, Vec3* at)
{
	if (!isPizzaMonster(e) || !e->pmGround.visible)
		return NULL;
	*flipped = e->pmGroundFlipped;
	*at = e->pmGroundPos;
	return &e->pmGround;
}
