// Leatherhead: the ninth stage's boss (a Boss, not a BossHenchman). It seeks its target's attack slot to tail slap
// (a few times over) then big bite, retreating after either; a big bite that lands grabs the player in its jaws. Now
// and then it burrows into one of the arena's trap holes and pops up out of the others (whack-a-mole). Enough hits
// within a while make it hold a grudge: armored, it answers straight away. Included at the end of enemy.c (after
// boss.inl).

enum { LH_SEEKING = 20, LH_RETREATING, LH_TAIL_SLAP, LH_BIG_BITE_ATTACK, LH_BIG_BITE_GRAB, LH_BIG_BITE_GRAB_RECOVERY,
       LH_WHACK_A_MOLE_START, LH_WHACK_A_MOLE_BURROW, LH_WHACK_A_MOLE_ATTACK };
enum { LH_ACTION_TAIL_SLAP, LH_ACTION_BIG_BITE, LH_ACTION_WHACK_A_MOLE, LH_ACTION_NONE };

#define LH_MAX_TRAPS 8

typedef struct LeatherheadState {
	int              actionPrevious, actionCurrent, actionNext;
	Vec3             retreatStartPosition;
	float            retreatDirection;
	LeatherheadTrap* targetOrder[LH_MAX_TRAPS]; // _whackAMoleTargetOrder
	int              targetOrderCount, targetOrderIndex;
	LeatherheadTrap* targetCurrent, *targetBurrowInto;
	int              repeatCounter, repeatTotal;
	bool             lastDecision;
	int              decisionRepeats;
	Vec3             previousFramePosition;
	int              tailSlapCounter;
	float            combatRingUpdateTimer, recomputePathTimer;
} LeatherheadState;

static bool isLeatherhead(const Enemy* e) { return e->boss && e->boss->lh; }
static void leatherheadInit(Enemy* e) { e->boss->lh = calloc(1, sizeof(LeatherheadState)); }
static LeatherheadState* LH(Enemy* e) { return e->boss->lh; }

// (attacks: tail slap standardAttack, big bite chargeAttack, its grab blastAttack, whack-a-mole laserFrenzyAttack)
static const AttackStats* lhTailSlap(const Enemy* e) { return e->boss->standardAttack; }
static const AttackStats* lhBigBite(const Enemy* e) { return e->boss->chargeAttack; }
static const AttackStats* lhBigBiteGrab(const Enemy* e) { return e->boss->blastAttack; }
static const AttackStats* lhWhackAMole(const Enemy* e) { return e->boss->laserFrenzyAttack; }

static int lhGrudgeHitCountCurrent(const Enemy* e)
{
	return sceneMultiplayerInt(e->c.scene, isEnraged(e) ? BD(e)->grudgeHitCountEnraged : BD(e)->grudgeHitCountNormal);
}

// Leatherhead.IsGrudgeReactionAvailable: enough hits taken and the grudge's memory run out, its cooldown over
static bool lhIsGrudgeReactionAvailable(const Enemy* e)
{
	const struct BossState* b = e->boss;
	if (b->grudgeHitReceivedCount >= lhGrudgeHitCountCurrent(e) && b->grudgeTimer <= 0)
		return b->reactionCooldownTimer <= 0;
	return false;
}

static void lhApplyAttackReach(Enemy* e, int action)
{
	if (action == LH_ACTION_TAIL_SLAP)
		e->currentAttackReach = charGetAttackReach(C(e), lhTailSlap(e));
	else if (action == LH_ACTION_BIG_BITE)
		e->currentAttackReach = charGetAttackReach(C(e), lhBigBite(e));
}

// CheckWhackAMoleDecision: a random yes or no, but never the same answer too many times running
static bool lhCheckWhackAMoleDecision(Enemy* e, Scene* s)
{
	LeatherheadState* l = LH(e);
	bool flag = sceneRandomDouble(s, "Leatherhead.CheckWhackAMoleDecision") < (double)BD(e)->whackAMoleDecisionChance;
	if (l->lastDecision == flag) {
		l->decisionRepeats++;
		if (l->decisionRepeats >= BD(e)->whackAMoleDecisionRepeatMax) {
			l->decisionRepeats = 1;
			l->lastDecision = !flag;
		}
	} else {
		l->decisionRepeats = 1;
		l->lastDecision = flag;
	}
	return l->lastDecision;
}

static void lhShuffleTargets(Enemy* e, Scene* s)
{
	LeatherheadState* l = LH(e);
	for (int n = l->targetOrderCount - 1; n > 0; n--) { // (Helpers.Shuffle)
		int k = sceneRandomInt(s, "Helpers.Shuffle", 0, n);
		LeatherheadTrap* v = l->targetOrder[k];
		l->targetOrder[k] = l->targetOrder[n];
		l->targetOrder[n] = v;
	}
}

static void lhRepopulateTargets(Enemy* e, Scene* s)
{
	LeatherheadState* l = LH(e);
	l->targetOrderCount = 0;
	for (int i = 0; i < s->objectCount && l->targetOrderCount < LH_MAX_TRAPS; i++)
		if (s->objects[i]->kind == OBJ_LEATHERHEAD_TRAP)
			l->targetOrder[l->targetOrderCount++] = (LeatherheadTrap*)s->objects[i];
	lhShuffleTargets(e, s);
	l->targetOrderIndex = 0;
}

static LeatherheadTrap* lhNextTarget(Enemy* e, Scene* s)
{
	LeatherheadState* l = LH(e);
	LeatherheadTrap* t = l->targetOrder[l->targetOrderIndex++];
	if (l->targetOrderIndex >= l->targetOrderCount) {
		lhShuffleTargets(e, s);
		l->targetOrderIndex = 0;
		if (l->targetOrderCount > 1 && l->targetOrder[0] == t)
			l->targetOrderIndex++;
	}
	return t;
}

static void lhSelectNextAction(Enemy* e, Scene* s)
{
	LeatherheadState* l = LH(e);
	bool grudge = lhIsGrudgeReactionAvailable(e);
	if (l->actionNext != LH_ACTION_NONE && !grudge)
		return;
	if (grudge) {
		Vec3 sp = e->slot ? slotPosition(e->slot, s, e) : (Vec3){ 0, 0, 0 };
		if (l->actionPrevious == LH_ACTION_TAIL_SLAP && l->tailSlapCounter <= 0 && lhCheckWhackAMoleDecision(e, s))
			l->actionNext = LH_ACTION_WHACK_A_MOLE;
		else if (e->target && e->slot && isTargetInAttackRange(e, sp.x, sp.y))
			l->actionNext = LH_ACTION_TAIL_SLAP;
		else if (l->actionPrevious != LH_ACTION_WHACK_A_MOLE && l->tailSlapCounter <= 0 && lhCheckWhackAMoleDecision(e, s))
			l->actionNext = LH_ACTION_WHACK_A_MOLE;
		else
			l->actionNext = LH_ACTION_TAIL_SLAP;
	} else if (l->actionPrevious == LH_ACTION_TAIL_SLAP) {
		l->actionNext = l->tailSlapCounter <= 0 ? LH_ACTION_BIG_BITE : LH_ACTION_TAIL_SLAP;
	} else if (l->actionPrevious == LH_ACTION_BIG_BITE && lhCheckWhackAMoleDecision(e, s)) {
		l->actionNext = LH_ACTION_WHACK_A_MOLE;
	} else {
		Range r = isEnraged(e) ? BD(e)->tailSlapCountEnraged : BD(e)->tailSlapCountNormal;
		l->tailSlapCounter = sceneRandomInt(s, "Leatherhead.SelectNextAction", (int)r.min, (int)r.max); // (Range.GetRandomInt)
		l->actionNext = LH_ACTION_TAIL_SLAP;
	}
	lhApplyAttackReach(e, l->actionNext);
}

static void lhStartAction(Enemy* e, Scene* s, int action)
{
	LeatherheadState* l = LH(e);
	l->actionNext = LH_ACTION_NONE;
	l->actionCurrent = action;
	l->actionPrevious = action;
	switch (action) {
	case LH_ACTION_TAIL_SLAP:
		l->tailSlapCounter--;
		changeState(e, s, LH_TAIL_SLAP);
		break;
	case LH_ACTION_BIG_BITE:
		changeState(e, s, LH_BIG_BITE_ATTACK);
		break;
	case LH_ACTION_WHACK_A_MOLE: {
		Range r = isEnraged(e) ? BD(e)->whackAMoleAttackCountEnraged : BD(e)->whackAMoleAttackCountNormal;
		l->repeatCounter = 0;
		l->repeatTotal = sceneRandomInt(s, "Leatherhead.StartAction", (int)r.min, (int)r.max); // (Range.GetRandomInt)
		changeState(e, s, LH_WHACK_A_MOLE_START);
		break;
	}
	}
}

static void lhStartGrudgeReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	lhSelectNextAction(e, s);
	b->reactionCooldownTimer = BD(e)->reactionCooldown;
	b->grudgeHitReceivedCount = 0;
	b->grudgeTimer = sceneMultiplayerFloat(s, isEnraged(e) ? BD(e)->grudgeRememberDurationEnraged
	                                                     : BD(e)->grudgeRememberDurationNormal);
	b->grudgeReactionActive = true;
	lhStartAction(e, s, LH(e)->actionNext);
}

static bool lhTryStartAttack(Enemy* e)
{
	if (!isReadyToAttack(e))
		return false;
	if (LH(e)->actionNext != LH_ACTION_NONE)
		return e->target != NULL;
	return false;
}

static void lhSelectAttack(Enemy* e, Scene* s)
{
	if (!canDoBehavior(e))
		return;
	lhSelectNextAction(e, s);
	lhStartAction(e, s, LH(e)->actionNext);
}

// Leatherhead.HandleSeekMovement: walking (running, enraged) toward its seek destination, turning toward it
static void lhHandleSeekMovement(Enemy* e)
{
	Character* c = C(e);
	if (!e->hasSeekDestination || c->turningAround || !e->canMove)
		return;
	Vec3 p = pos(e);
	float vx = e->seekDestination[0] - p.x, vy = e->seekDestination[1] - p.y;
	normalize(&vx, &vy);
	bool noTurnAnim = c->cls->turnAnim[0] == 0;
	if (isEnraged(e))
		runInDirection(e, c->scene, vx, vy, c->cls->runSpeed * enemyMoveFactor(e), c->cls->runAcceleration * enemyMoveFactor(e));
	else
		walkInDirection(e, vx, vy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), noTurnAnim);
	if (!noTurnAnim && c->maxSpeed.x != 0) {
		int n = signi(c->maxSpeed.x);
		if (n != charHValue(c)) {
			charTurnToFacePosition(c, (Vec3){ p.x + 1.0f * (float)n, p.y, p.z });
			bossSetAnimationSpeed(e, 1);
		}
	}
}

// Leatherhead.CheckCombatRingSlot: once a second, the target's closest attack slot (false: it just took one)
static bool lhCheckCombatRingSlot(Enemy* e, Scene* s, float dt)
{
	LeatherheadState* l = LH(e);
	if (!e->target)
		return true;
	l->combatRingUpdateTimer -= dt;
	if (l->combatRingUpdateTimer <= 0) {
		l->combatRingUpdateTimer = 1;
		CombatRingSlot* slot = getClosestSlot(e, s, SLOT_ATTACK, NULL);
		if (slot) {
			enemyAcquireSlot(e, s, slot);
			return false;
		}
	}
	return true;
}

static void lhApplyInterruptedAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = fminf(e->attackCooldownTimer, BD(e)->actionInterruptCooldown[s->difficulty]);
}

// ---- States ----

static void lhStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	// Boss.StateIdle: Enemy's, then its target, facing it, and an attack if it can
	baseStateIdle(e, s, step, dt);
	if (step == STEP_TICK) {
		if (!c->turningAround)
			bossUpdateTarget(e, s);
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		if (lhTryStartAttack(e))
			lhSelectAttack(e, s);
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		break;
	case STEP_TICK:
		if (lhIsGrudgeReactionAvailable(e)) {
			lhStartGrudgeReaction(e, s);
		} else if (isReadyToAttack(e)) {
			lhCheckCombatRingSlot(e, s, dt);
			if (!e->slot)
				break;
			lhSelectNextAction(e, s);
			if (LH(e)->actionNext == LH_ACTION_WHACK_A_MOLE) {
				if (lhTryStartAttack(e))
					lhSelectAttack(e, s);
			} else {
				Vec3 sp = slotPosition(e->slot, s, e);
				setSeekDestination(e, true, sp.x, sp.y);
				changeState(e, s, LH_SEEKING);
			}
		}
		break;
	}
}

static void lhStateSeeking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		B(e)->reactionCooldownTimer = 0;
		break;
	case STEP_TICK: {
		if (!charIsFrozen(c) && !charOnGround(c)) {
			changeState(e, s, ENEMY_FALL);
			break;
		}
		if (lhIsGrudgeReactionAvailable(e)) {
			lhStartGrudgeReaction(e, s);
			break;
		}
		lhSelectNextAction(e, s);
		if (LH(e)->actionNext == LH_ACTION_WHACK_A_MOLE && lhTryStartAttack(e)) {
			lhSelectAttack(e, s);
			break;
		}
		lhCheckCombatRingSlot(e, s, dt);
		if (!e->slot) {
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		Vec3 sp = slotPosition(e->slot, s, e);
		bool same = e->hasSeekDestination && e->seekDestination[0] == sp.x && e->seekDestination[1] == sp.y;
		if (!same) // (SetSeekDestination(value, changed))
			setSeekDestination(e, true, sp.x, sp.y);
		if (!e->hasSeekDestination)
			break;
		if (e->hasSeekDestination && (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c)) && e->target) {
			float vx = e->seekDestination[0], vy = e->seekDestination[1];
			Vec3 t = e->target->c.obj.pos;
			if (charHasCollidedWithPlayfieldOnX(c))
				vx = c->col.correction.x > 0 ? fmaxf(vx, t.x) : fminf(vx, t.x);
			if (charHasCollidedWithPlayfieldOnY(c))
				vy = c->col.correction.y > 0 ? fmaxf(vy, t.y) : fminf(vy, t.y);
			if (vx != e->seekDestination[0] || vy != e->seekDestination[1])
				setSeekDestination(e, true, vx, vy);
		}
		lhHandleSeekMovement(e);
		if (e->target) {
			Vec3 p = pos(e), t = e->target->c.obj.pos;
			float n = dist2(p.x, p.y, t.x, t.y);
			if (F(e)->alwaysFaceTargetDist < 0 || (n < e->alwaysFaceTargetDistSqr && fabsf(t.x - p.x) >= 32))
				charTurnToFace(c, &e->target->c.obj);
		}
		if (e->hasSeekDestination && isOnGround(e) && hasReachedSeekDestination(e)) {
			if (lhTryStartAttack(e))
				lhSelectAttack(e, s);
			else
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopWalk(e);
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		break;
	}
}

static void lhStateRetreating(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	LeatherheadState* l = LH(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		B(e)->reactionCooldownTimer = 0;
		l->retreatStartPosition = pos(e);
		l->retreatDirection = (float)(-charHValue(c));
		moveInDirection(e, l->retreatDirection, 0, c->cls->runSpeed, c->cls->runAcceleration, false);
		play(e, "WalkBack");
		bossSetAnimationSpeed(e, 1.5f);
		c->localTimer = 0;
		break;
	case STEP_TICK:
		if (lhIsGrudgeReactionAvailable(e)) {
			lhStartGrudgeReaction(e, s);
			break;
		}
		bossUpdateTarget(e, s);
		c->localTimer += dt;
		if (fabsf(pos(e).x - l->retreatStartPosition.x) >= BD(e)->retreatDistance) {
			c->obj.pos.x = l->retreatStartPosition.x + l->retreatDirection * BD(e)->retreatDistance;
			sceneInvalidate(s, &c->obj);
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		if (c->localTimer >= 0.1f && (charHasCollidedWithPlayfieldOnX(c) || c->col.camera.x != 0))
			changeState(e, s, ENEMY_IDLE);
		break;
	case STEP_DESTRUCTOR:
		stopWalk(e);
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		break;
	}
}

static void lhStateTailSlap(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (B(e)->grudgeReactionActive)
			c->hasArmor = true;
		c->currentAttack = lhTailSlap(e);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK:
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void lhStateBigBiteAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = lhBigBite(e);
		float loop = animDurationByName(e, lhBigBite(e)->animLoop);
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = fmaxf(loop, BD(e)->bigBiteDuration);
		Impulse imp = BD(e)->bigBiteImpulse;
		if (!impulseIsEmpty(imp)) {
			charInitializePushback(c, imp, (Vec3){ (float)charHValue(c), 0, 0 });
			charApplyPushback(c, NULL);
		}
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	}
	case STEP_TICK:
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void lhStateBigBiteGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel.z = charGravityAccel(c);
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->currentAttack = lhBigBiteGrab(e);
		play(e, lhBigBiteGrab(e)->anim);
		if (e->target)
			playerStartBigBiteGrab(e->target, e, c->currentAttack, BD(e)->bigBiteGrabDamageDelay,
			                       BD(e)->bigBiteGrabDamageRepetitions);
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (c->anim.finished && animIs(e, lhBigBiteGrab(e)->anim))
			play(e, lhBigBiteGrab(e)->animLoop);
		if (lhIsGrudgeReactionAvailable(e) && e->target)
			playerInterruptBigBiteGrab(e->target);
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted && e->target)
			playerInterruptBigBiteGrab(e->target);
		if (e->target)
			playerStartGrabRecovery(e->target);
		break;
	}
}

static void lhStateBigBiteGrabRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, lhBigBiteGrab(e)->animRecovery);
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			play(e, getIdleAnim(c));
			changeState(e, s, LH_RETREATING);
		}
		break;
	case STEP_DESTRUCTOR:
		c->currentAttack = NULL;
		break;
	}
}

static void lhRunToTrap(Enemy* e, Scene* s, const LeatherheadTrap* t)
{
	Vec3 p = pos(e);
	float vx = t->obj.pos.x - p.x, vy = t->obj.pos.y - p.y;
	normalize(&vx, &vy);
	runInDirection(e, s, vx, vy, BD(e)->whackAMoleRunToHoleSpeed, BD(e)->whackAMoleRunToHoleAcceleration);
}

static void lhStateWhackAMoleStart(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	LeatherheadState* l = LH(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		// The nearest trap (the last of equals)
		LeatherheadTrap* best = NULL;
		float bestD = 999999.0f;
		for (int i = 0; i < s->objectCount; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind != OBJ_LEATHERHEAD_TRAP)
				continue;
			float d = dist2(o->pos.x, o->pos.y, pos(e).x, pos(e).y);
			if (d <= bestD) {
				best = (LeatherheadTrap*)o;
				bestD = d;
			}
		}
		if (best)
			lhRunToTrap(e, s, best);
		l->targetCurrent = best;
		l->targetBurrowInto = NULL;
		l->previousFramePosition = pos(e);
		c->hasArmor = true;
		c->canBeMovedByClientAttack = false;
		c->canBePushedBack = false;
		c->localTimer = 5;
		l->recomputePathTimer = 0.6f;
		break;
	}
	case STEP_TICK:
		c->localTimer -= dt;
		if (l->targetCurrent) {
			l->recomputePathTimer -= dt;
			if (l->recomputePathTimer <= 0) {
				lhRunToTrap(e, s, l->targetCurrent);
				l->recomputePathTimer = 0.6f;
			}
			if (!leatherheadTrapIsOpen(l->targetCurrent))
				leatherheadTrapOpen(l->targetCurrent, BD(e)->whackAMoleOpenTrapSpeedOnBurrow);
		}
		if (isOnGround(e) && l->targetCurrent) {
			Vec3 tp = l->targetCurrent->obj.pos;
			float n = dist2(tp.x, tp.y, pos(e).x, pos(e).y);
			float n2 = dist2(tp.x, tp.y, l->previousFramePosition.x, l->previousFramePosition.y);
			if (n > n2 + 256 || n <= 256 || c->localTimer <= 0) {
				uint16_t flags = 0;
				c->obj.pos = (Vec3){ tp.x, tp.y, (float)physicsHeightAt(s->map, tp.x, tp.y, &flags) };
				sceneInvalidate(s, &c->obj);
				c->speed = (Vec3){ 0, 0, c->speed.z };
				c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
				play(e, getIdleAnim(c));
				if (leatherheadTrapIsOpen(l->targetCurrent)) {
					changeState(e, s, LH_WHACK_A_MOLE_BURROW);
					break;
				}
			}
		}
		l->previousFramePosition = pos(e);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->canBeMovedByClientAttack = true;
		c->canBePushedBack = true;
		stopWalk(e);
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		l->targetBurrowInto = l->targetCurrent;
		l->targetCurrent = NULL;
		break;
	}
}

static void lhStateWhackAMoleBurrow(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	LeatherheadState* l = LH(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->hasArmor = true;
		c->canBeMovedByClientAttack = false;
		play(e, "EnterTrap");
		bossSetAnimationSpeed(e, enragedFactor(e));
		c->localTimer = l->repeatCounter == 0 ? BD(e)->whackAMoleBurrowInitialDuration : BD(e)->whackAMoleBurrowRepeatDuration;
		float k = isEnraged(e) ? BD(e)->whackAMoleBurrowSpeedMultiplierEnraged : 1.0f;
		c->localTimer = k > 0 ? c->localTimer / k : 0;
		break;
	}
	case STEP_TICK:
		if (c->anim.visible && c->anim.finished) {
			charStopAnimation(c);
			c->shadowVisible = false;
			if (l->targetBurrowInto)
				leatherheadTrapClose(l->targetBurrowInto);
		} else if (!c->anim.visible) {
			if (!l->targetCurrent)
				l->targetCurrent = lhNextTarget(e, s);
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, LH_WHACK_A_MOLE_ATTACK);
		}
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		l->targetBurrowInto = NULL;
		if (c->nextState != LH_WHACK_A_MOLE_ATTACK)
			c->shadowVisible = true;
		c->hasArmor = false;
		c->canBeMovedByClientAttack = true;
		animatorResume(&c->anim);
		break;
	}
}

static void lhStateWhackAMoleAttack(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	LeatherheadState* l = LH(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charStartBodyAttack(c, lhWhackAMole(e));
		l->repeatCounter++;
		if (l->targetCurrent) { // (TeleportTo: on the floor at the trap, and it opens)
			Vec3 tp = l->targetCurrent->obj.pos;
			uint16_t flags = 0;
			c->obj.pos = (Vec3){ tp.x, tp.y, (float)physicsHeightAt(s->map, tp.x, tp.y, &flags) };
			sceneInvalidate(s, &c->obj);
			leatherheadTrapOpen(l->targetCurrent, BD(e)->whackAMoleOpenTrapSpeedOnAttack);
		}
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->speed = (Vec3){ 0, 0, BD(e)->whackAMoleJumpImpulseZ };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		// Toward the traps' center, or halfway to its target when that one's close
		float dx = 0, dy = 0, cx = 0, cy = 0;
		int n = 0;
		for (int i = 0; i < s->objectCount; i++)
			if (s->objects[i]->kind == OBJ_LEATHERHEAD_TRAP) {
				cx += s->objects[i]->pos.x;
				cy += s->objects[i]->pos.y;
				n++;
			}
		if (n > 0) {
			float inv = 1.0f / (float)n; // (Vector2 / float)
			cx *= inv;
			cy *= inv;
			vec2FromAngle(vec2Angle(cx - pos(e).x, cy - pos(e).y), &dx, &dy); // (AngleTo, Vector2FromAngle)
		}
		if (e->target) {
			Vec3 t = e->target->c.obj.pos, p = pos(e);
			if ((float)sqrt((double)dist2(p.x, p.y, t.x, t.y)) < 128) {
				dx = (t.x + p.x) / 2.0f - p.x;
				dy = (t.y + p.y) / 2.0f - p.y;
				normalize(&dx, &dy);
			}
		}
		moveInDirection(e, dx, dy, BD(e)->whackAMoleJumpSpeed, BD(e)->whackAMoleJumpAcceleration, true);
		play(e, "HeadbuttUp");
		scenePlaySound(s, BD(e)->whackAMoleJumpOutSound);
		c->shadowVisible = true;
		c->hasArmor = true;
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		break;
	}
	case STEP_TICK:
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		if (!(c->speed.z <= 0))
			break;
		if (charHasCollidedWithPlayfieldOnZ(c)) {
			if (l->repeatCounter < l->repeatTotal) {
				changeState(e, s, LH_WHACK_A_MOLE_START);
				break;
			}
			spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			changeState(e, s, ENEMY_IDLE);
		} else if (!animIs(e, "HeadbuttFall")) {
			play(e, "HeadbuttFall");
			if (l->targetCurrent)
				leatherheadTrapClose(l->targetCurrent);
		}
		break;
	case STEP_DESTRUCTOR:
		c->shadowVisible = true;
		e->attackCooldownTimer = 0;
		B(e)->grudgeHitReceivedCount = 0;
		l->targetCurrent = NULL;
		charStopBodyAttack(c);
		c->hasArmor = false;
		break;
	}
}

// Leatherhead's states and its overrides of Boss's (true: handled)
static bool leatherheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:                 lhStateIdle(e, s, step, dt); return true;
	case LH_SEEKING:                 lhStateSeeking(e, s, step, dt); return true;
	case LH_RETREATING:              lhStateRetreating(e, s, step, dt); return true;
	case LH_TAIL_SLAP:               lhStateTailSlap(e, s, step, dt); return true;
	case LH_BIG_BITE_ATTACK:         lhStateBigBiteAttack(e, s, step, dt); return true;
	case LH_BIG_BITE_GRAB:           lhStateBigBiteGrab(e, s, step, dt); return true;
	case LH_BIG_BITE_GRAB_RECOVERY:  lhStateBigBiteGrabRecovery(e, s, step, dt); return true;
	case LH_WHACK_A_MOLE_START:      lhStateWhackAMoleStart(e, s, step, dt); return true;
	case LH_WHACK_A_MOLE_BURROW:     lhStateWhackAMoleBurrow(e, s, step, dt); return true;
	case LH_WHACK_A_MOLE_ATTACK:     lhStateWhackAMoleAttack(e, s, step, dt); return true;
	}
	return false;
}

// ---- Hooks ----

// Leatherhead.Reset (after Boss's)
static void leatherheadReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	LeatherheadState* l = LH(e);
	e->c.collisionMask |= COL_CAMERA;
	l->combatRingUpdateTimer = 0;
	l->actionPrevious = l->actionCurrent = l->actionNext = LH_ACTION_NONE;
	l->retreatStartPosition = (Vec3){ 0, 0, 0 };
	l->retreatDirection = 0;
	l->targetOrderCount = 0;
	l->targetOrderIndex = 0;
	l->repeatCounter = l->repeatTotal = 0;
	l->lastDecision = false;
	l->decisionRepeats = 0;
	lhRepopulateTargets(e, s);
	l->tailSlapCounter = 0;
	b->reactionCooldownTimer = 0;
	b->grudgeHitReceivedCount = 0;
	b->grudgeTimer = 0;
	b->grudgeReactionActive = false;
	b->lastIsGrudgeReactionAvailable = false;
	applyInitialAttackCooldown(e, s);
}

// Leatherhead.Tick's part (after Boss's): the grudge's timers run (not while KO)
static void leatherheadTick(Enemy* e, float dt)
{
	struct BossState* b = B(e);
	if (!isInStateKO(&e->c)) {
		b->reactionCooldownTimer -= dt;
		b->grudgeTimer -= dt;
	}
	b->lastIsGrudgeReactionAvailable = lhIsGrudgeReactionAvailable(e);
}

// Leatherhead.OnHurtEnd
static void leatherheadOnHurtEnd(Enemy* e, Scene* s)
{
	Character* c = C(e);
	bossUpdateTarget(e, s);
	charFaceObject(c, e->target ? &e->target->c.obj : NULL);
	LH(e)->combatRingUpdateTimer = 0;
	lhApplyInterruptedAttackCooldown(e, s);
	if (lhIsGrudgeReactionAvailable(e))
		lhStartGrudgeReaction(e, s);
	else
		changeState(e, s, ENEMY_IDLE);
}

// Leatherhead.OnAttackEnd: after a tail slap or big bite it backs off
static void leatherheadOnAttackEnd(Enemy* e, Scene* s)
{
	const AttackStats* cur = e->c.currentAttack;
	B(e)->grudgeReactionActive = false;
	if (cur == lhTailSlap(e) || cur == lhBigBite(e))
		changeState(e, s, LH_RETREATING);
	else
		changeState(e, s, ENEMY_IDLE);
}

// Leatherhead.OnAttackOutcome (after Character's): a big bite that hurt a player grabs them
static void leatherheadOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	if (r->valid && r->victim && r->result == RESULT_HURT && e->c.currentAttack == lhBigBite(e) &&
	    r->victim->kind == OBJ_PLAYER) {
		Player* p = (Player*)r->victim;
		if (p->c.cvt->canCurrentlyBeGrabbed(&p->c))
			changeState(e, s, LH_BIG_BITE_GRAB); // StartBigBiteGrab
	}
}

// Leatherhead.OnSpecialGrabVictimInterrupt: let go early, it recovers
static void leatherheadOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	if (inState(e, LH_BIG_BITE_GRAB) && !isKO(e)) {
		C(e)->wasStateInterrupted = false;
		changeState(e, s, LH_BIG_BITE_GRAB_RECOVERY); // StartGrabRecovery
	}
}
