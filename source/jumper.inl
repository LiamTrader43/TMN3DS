// JumperGrabber and its kind (included by enemy.c): Mouser (hops about, jumps at its target to bite and hang on,
// charges from afar), MotherMouser (a big one that swallows the player and spits out mousers) and Rat (the Rat
// King's).

static bool isMouserFamily(const Enemy* e)
{
	int k = F(e)->kind;
	return k == ENEMY_MOUSER || k == ENEMY_MOTHER_MOUSER || k == ENEMY_RAT;
}
static bool isMotherMouser(const Enemy* e) { return F(e)->kind == ENEMY_MOTHER_MOUSER; }
static bool isRat(const Enemy* e) { return F(e)->kind == ENEMY_RAT; }

static float distSq2D(Vec3 a, Vec3 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

// The grab and the charge
static const AttackStats* jumperGrabAttack(const Enemy* e) { return e->specialAttack2; }
static const AttackStats* mouserChargeAttack(const Enemy* e) { return e->specialAttack; }

// JumperGrabber.Reset and Mouser's (its default attack and reach, its melee's: EnemySpawn's reset already), and
// MotherMouser's
static void jumperReset(Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	e->attackDistSqr = (Range){ f->attackDistance.min * f->attackDistance.min, f->attackDistance.max * f->attackDistance.max };
	e->attackBiteDistSqr = f->attackBiteDistance * f->attackBiteDistance;
	e->chargeMinDistSqr = f->chargeMinimumDistance * f->chargeMinimumDistance;
	e->chargeBiteJumpMinDistSqr = f->chargeBiteJumpDistance * f->chargeBiteJumpDistance;
	e->seekDestinationResetOnLand = true;
	e->isRunInCharge = false;
	e->hasDoneRunInCharge = false;
	if (isRat(e))
		e->locallyControlled = false; // (Rat.Reset)
	if (isMotherMouser(e)) {
		e->spawnedMouserCount = 0;
		e->shouldTryToAttackAtSeekDestination = false;
		e->spawnTimer = 0;
		e->mousersLeftToSpawn = 0;
		e->lifetimeSpawnedMouserCount = 0;
	}
}

// Mouser.NeedsTokenToAttack: not for its run-in charge
static bool mouserNeedsTokenToAttack(const Enemy* e) { return !e->isRunInCharge; }

// Mouser.DoRunInCharge: straight into its charge, then EnemySpawn's (CanCharge: its run-in charge not done yet):
// placed off screen, shown
static void mouserDoRunInCharge(Enemy* e, Scene* s)
{
	e->hasDoneRunInCharge = false;
	e->isRunInCharge = true;
	changeState(e, s, MOUSER_CHARGE);
	repositionForRunIn(e, s);
	charSetBodyEnabled(&e->c, s, true);
	e->c.anim.visible = true;
	e->c.shadowVisible = true;
}

// JumperGrabber.TryStartAttack: ready, on the ground, its target at jumping distance
static bool jumperTryStartAttack(Enemy* e, bool priority)
{
	if (isReadyToAttack(e) && e->target && e->slot && isOnGround(e) &&
	    rangeIsWithin(e->attackDistSqr, distSq2D(pos(e), e->target->c.obj.pos))) {
		if (needsTokenToAttack(e))
			return requestSlotToken(e, priority);
		return true;
	}
	return false;
}

// Mouser.CanCharge
static bool mouserCanCharge(const Enemy* e)
{
	if (isRat(e))
		return false;
	if (e->strategy != STRAT_RUN_IN_CHARGE || e->hasDoneRunInCharge)
		return e->c.obj.visibleOnScreen && isOnGround(e) && isReadyToAttack(e) && e->target && e->slot;
	return true;
}

// ---- Rat ----

enum { RAT_SPAWN = 44, RAT_IN_STAMPEDE };

// Rat.GetVulnerabilityBox: nothing to hit in a stampede
bool enemyHasNoVulnerability(const Enemy* e) { return isRat(e) && e->c.state == RAT_IN_STAMPEDE; }

// Rat.SetupRatInStampede: straight into the fight (its spawn), and off across the screen
static void ratSetupInStampede(Enemy* e, Scene* s)
{
	spawnChangeState(e, s, SPAWN_COMBAT);
	changeState(e, s, RAT_IN_STAMPEDE);
}

// Rat.BiteGrabPlayer: straight onto the player, biting (a stampede rat's catch)
static void ratBiteGrabPlayer(Enemy* e, Scene* s, Player* p)
{
	setTarget(e, s, p);
	spawnChangeState(e, s, SPAWN_COMBAT);
	e->isBiteGrabImmediateFromSpawn = true;
	changeState(e, s, JUMPER_BITE_GRAB);
}

// Rat.StateSpawn: its spawning animation, then it waits
static void ratStateSpawn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	if (step == STEP_CONSTRUCTOR)
		play(e, "Spawn");
	else if (step == STEP_TICK && C(e)->anim.finished)
		changeState(e, s, ENEMY_PENDING);
}

// Rat.StateInStampede: a run straight across (it touches nothing but players); off the far side, gone
static void ratStateInStampede(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		resetSpeed(c);
		c->collisionMask = 0;
		runInDirection(e, s, c->obj.flipped ? -1.0f : 1.0f, 0, c->cls->runSpeed, c->cls->runAcceleration);
		c->currentAttack = e->specialAttack3;
		c->currentAttackDamage = damageInfoGenerate(c->currentAttack, &c->obj);
		break;
	case STEP_TICK: {
		Rect z = sceneScreenZone(s);
		Rect v = charVisibilityZone(c);
		bool past = (c->obj.flipped && v.x + v.w < z.x) || (!c->obj.flipped && v.x > z.x + z.w);
		if (!c->obj.visibleOnScreen && past)
			despawn(e, s);
		break;
	}
	case STEP_DESTRUCTOR:
		c->currentAttack = NULL;
		c->currentAttackDamage.valid = false;
		break;
	}
}

// Rat.StateKO: it runs off the nearer side of the screen, and is gone
static void ratStateKO(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		e->isActiveInWave = false;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		e->wantsToReleaseCurrentSlot = true;
		resetSpeed(c);
		c->collisionMask = 0;
		Rect z = sceneScreenZone(s);
		float dir = pos(e).x > s->camera->x + CAMERA_FRAME_W / 2.0f ? (float)z.w : -(float)z.w;
		runInDirection(e, s, dir, 0, c->cls->runSpeed, c->cls->runAcceleration);
		break;
	}
	case STEP_TICK:
		if (!c->obj.visibleOnScreen)
			despawn(e, s);
		break;
	}
}

// Rat.OnAttackOutcome (after Mouser's): a stampede rat running into a player sends one of the king's to bite on
static void ratOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	if (!r->valid || !r->victim || e->c.state != RAT_IN_STAMPEDE)
		return;
	Enemy* owner = e->ratOwner;
	if ((owner == NULL || enemyRatKingCanSpawnRat(owner)) && r->victim->kind == OBJ_PLAYER) {
		Player* p = (Player*)r->victim;
		if (p->c.canBeHurt && charCanCurrentlyBeGrabbed(&p->c) && owner)
			enemyRatKingSpawnRatToGrab(owner, s, p);
	}
}

// JumperGrabber.Tick (after Enemy's): fully on screen, it stays on it; Mouser.Tick: its mother gone and it off
// screen, it's gone too; MotherMouser.Tick: one of its mousers gone, it can spawn another
static void jumperTick(Enemy* e, Scene* s)
{
	Character* c = C(e);
	bool collideWithCamera = !isRat(e) || (c->state != 45 && c->state != ENEMY_KO); // (Rat: not in a stampede or KO)
	if (isFullyOnScreen(e, s) && collideWithCamera)
		c->collisionMask |= COL_CAMERA;
	if (e->creator && !e->creator->c.obj.active && !c->obj.visibleOnScreen && !isInStateKO(c))
		changeState(e, s, koStateOf(e)); // ("Force Despawn": Kill)
	if (isMotherMouser(e))
		for (int i = 0; i < e->spawnedMouserCount; i++) {
			if (!e->spawnedMousers[i] || !e->spawnedMousers[i]->c.obj.active) {
				memmove(&e->spawnedMousers[i], &e->spawnedMousers[i + 1],
				        (size_t)(e->spawnedMouserCount - i - 1) * sizeof(e->spawnedMousers[0]));
				e->spawnedMouserCount--;
				break;
			}
		}
}

// JumperGrabber.StartBiteGrab
static void jumperStartBiteGrab(Enemy* e, Scene* s)
{
	e->isBiteGrabImmediateFromSpawn = false;
	changeState(e, s, JUMPER_BITE_GRAB);
}

// JumperGrabber.OnAttackOutcome and Mouser's: a bite (or its charge) landing on a player it can grab, it hangs on
static void jumperOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	Character* c = C(e);
	if (!r->victim || r->victim->kind != OBJ_PLAYER || r->result != 0)
		return;
	Player* p = (Player*)r->victim;
	if (c->currentAttack == e->meleeAttack && playerCanCurrentlyBeSmallBiteGrabbed(p))
		jumperStartBiteGrab(e, s);
	if (isMouserFamily(e) && c->currentAttack == mouserChargeAttack(e) && charCanCurrentlyBeGrabbed(&p->c)) // (Mouser's)
		jumperStartBiteGrab(e, s);
}

static void jumperAfterAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	jumperOnAttackOutcome(e, s, r);
	if (isRat(e))
		ratOnAttackOutcome(e, s, r);
}

// JumperGrabber.ProcessAttackBoxCollisionsDetected: its bite only touches its target
bool enemyMeleeOnlyHitsTarget(const Enemy* e, const Character* victim)
{
	return isJumperGrabber(e) && e->c.currentAttack == e->meleeAttack && (const Character*)e->target != victim;
}

// JumperGrabber.OnSpecialGrabVictimInterrupt: its victim out of the bite, it hops off
static void jumperOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	if (C(e)->state != JUMPER_BITE_GRAB || isKO(e))
		return;
	C(e)->wasStateInterrupted = false;
	changeState(e, s, JUMPER_BITE_GRAB_RECOVERY); // (StartGrabRecovery)
}

// Mouser.HandleSeekMovement: it hops to its destination (wait, wind up, jump, land), facing the way
static void mouserHandleSeekMovement(Enemy* e, Scene* s, float dt, float* outX, float* outY)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	*outX = *outY = 0;
	if (!e->hasSeekDestination)
		return;
	float vx = e->seekDestination[0] - pos(e).x, vy = e->seekDestination[1] - pos(e).y;
	normalize(&vx, &vy);
	*outX = vx;
	*outY = vy;
	const char* idle = getIdleAnim(c);
	c->localTimer -= dt;
	if (c->localTimer < 0 && animIs(e, idle)) {
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		charSetFlipped(c, vx < 0);
		play(e, "JumpAntic");
		return;
	}
	if (isOnGround(e) && !animIs(e, idle) && !animIs(e, "JumpAntic") && !animIs(e, "JumpImpact")) {
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, "JumpImpact");
		spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
	}
	if (c->anim.finished) {
		if (animIs(e, "JumpAntic")) {
			moveInDirection(e, vx, vy, c->cls->walkSpeed, 0, true);
			c->speed.z = f->jumpVerticalSpeed;
			play(e, "JumpUp");
		} else if (animIs(e, "JumpImpact")) {
			play(e, idle);
			c->localTimer = f->jumpDelay;
			if (e->seekDestinationResetOnLand)
				setSeekDestination(e, true, pos(e).x, pos(e).y);
		}
	} else if (animIs(e, "JumpUp") && c->speed.z < f->jumpPeakRequiredSpeed) {
		play(e, "JumpPeak");
	} else if (animIs(e, "JumpPeak") && c->speed.z < -f->jumpPeakRequiredSpeed) {
		play(e, "JumpDown");
	}
}

// Mouser.StateIdle, then JumperGrabber's (the same again), before EnemySpawn's: with a slot it seeks
static void mouserStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_TICK)
		for (int k = 0; k < 2; k++) {
			if (!e->slot)
				checkCombatRingSlot(e, s, dt);
			if (e->slot)
				changeState(e, s, ENEMY_SEEKING);
		}
	stateIdle(e, s, step, dt);
}

// MotherMouser.StateSeeking (its mousers, every so often), then Mouser's (a charge from afar), then EnemySpawn's
static void mouserStateSeeking(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	if (step == STEP_TICK && isMotherMouser(e)) {
		e->spawnTimer -= dt;
		if (e->spawnTimer <= 0 && animIs(e, getIdleAnim(c)) && e->spawnedMouserCount < sceneMultiplayerInt(s, F(e)->mouserSpawnMaxInstances) &&
		    (!gSurvival || e->lifetimeSpawnedMouserCount < F(e)->survivalLifetimeSpawnMaxInstances)) {
			changeState(e, s, MOTHER_MOUSER_SPAWN_MOUSER);
			e->spawnTimer = sceneRandomFloat(s, "MotherMouser.StateSeeking", F(e)->mouserSpawnDelay.min, F(e)->mouserSpawnDelay.max);
			return;
		}
	}
	if (step == STEP_CONSTRUCTOR) {
		e->seekDestinationResetOnLand = true;
	} else if (step == STEP_TICK && mouserCanCharge(e) && distSq2D(pos(e), e->target->c.obj.pos) > e->chargeMinDistSqr) {
		float val = e->target->c.obj.pos.y - pos(e).y;
		if (rangeIsWithin(mouserChargeAttack(e)->depth, val) && (!needsTokenToAttack(e) || requestSlotToken(e, false))) {
			changeState(e, s, MOUSER_CHARGE);
			return;
		}
	}
	stateSeeking(e, s, step, dt);
}

// JumperGrabber.StateAttackDefault: a jump at its target (just short of it), biting on the way down when close
static void jumperStateAttackDefault(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = e->defaultAttack;
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		Vec3 t = e->target ? e->target->c.obj.pos : (Vec3){ 0, 0, 0 };
		e->targetJumpAttackPos = (Vec3){ t.x + (!c->obj.flipped ? -38.0f : 38.0f), t.y, t.z + 48.0f };
		play(e, "JumpAntic");
		break;
	}
	case STEP_TICK: {
		if (isOnGround(e) && animIs(e, "JumpDown")) {
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			play(e, "JumpImpact");
			spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
		}
		if (c->anim.finished) {
			if (animIs(e, "JumpAntic")) {
				play(e, "JumpUp");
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
						float vz = (z - charGravityAccel(c) * 0.5f * t * t) / t;
						float lo = f->attackDistanceToTimeRatio[1] / 1.5f, hi = f->attackDistanceToTimeRatio[1] * 2.0f;
						vz = vz < lo ? lo : vz > hi ? hi : vz;
						c->speed = (Vec3){ nx * sp, ny * sp, vz };
						c->maxSpeed = (Vec3){ nx * sp, ny * sp, charGravityMax(c) };
						c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
						break;
					}
				}
				onAttackEnd(e, s);
				break;
			}
			if (animIs(e, "JumpImpact")) {
				onAttackEnd(e, s);
				break;
			}
		} else if (animIs(e, "JumpUp") && c->speed.z < f->jumpPeakRequiredSpeed) {
			play(e, "JumpPeak");
		} else if (animIs(e, "JumpPeak") && c->speed.z < -f->jumpPeakRequiredSpeed) {
			play(e, "JumpDown");
		}
		if ((animIs(e, "JumpUp") || animIs(e, "JumpPeak") || animIs(e, "JumpDown")) && e->target &&
		    distSq2D(e->target->c.obj.pos, pos(e)) < e->attackBiteDistSqr &&
		    rangeIntersects(rangeOffset(c->currentAttack->depth, pos(e).y), charVulnBoxDepth(&e->target->c))) {
			startAttack(e, s);
			c->hasAttackLoopTimer = false;
		}
		if (c->currentAttack && animIs(e, c->currentAttack->anim) && charUpdateAttack(c, s, dt, HOMING_NORMAL))
			play(e, "JumpDown");
		break;
	}
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, false);
		break;
	}
}

// MotherMouser.StateAttackDefault: its bite, a plain attack
static void motherMouserStateAttackDefault(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->defaultAttack;
		e->consecutiveAttackCount++;
	}
	baseStateAttack(e, s, step, dt);
}

// JumperGrabber.StateBiteGrab: on its victim (it holds the player's bite reaction), level with it
static void jumperStateBiteGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	Player* t = e->target;
	switch (step) {
	case STEP_CONSTRUCTOR:
		resetSpeed(c);
		c->currentAttack = jumperGrabAttack(e);
		play(e, c->currentAttack->animLoop);
		if (t) {
			playerStartSmallBiteGrab(t, e, c->currentAttack, F(e)->biteGrabDamageDelay, F(e)->biteGrabDamageRepetitions,
			                         e->isBiteGrabImmediateFromSpawn);
			charSetFlipped(c, t->c.obj.flipped);
			c->obj.pos = (Vec3){ t->c.obj.pos.x, t->c.obj.pos.y + c->cls->grabVictimOffset[1], t->c.obj.pos.z };
		}
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (t)
			c->obj.pos = (Vec3){ t->c.obj.pos.x, t->c.obj.pos.y + c->cls->grabVictimOffset[1], t->c.obj.pos.z };
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted && t)
			playerInterruptSmallBiteGrab(t);
		if (t)
			playerStartGrabRecovery(t);
		e->isBiteGrabImmediateFromSpawn = false;
		charRepositionOutsideWalls(c, s);
		break;
	}
}

// MotherMouser.StateBiteGrab: the player in its mouth (the player's big bite reaction)
static void motherMouserStateBiteGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)s;
	(void)dt;
	Character* c = C(e);
	Player* t = e->target;
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel.z = charGravityAccel(c);
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->currentAttack = jumperGrabAttack(e);
		if (t)
			playerStartBigBiteGrab(t, e, c->currentAttack, F(e)->biteGrabDamageDelay, F(e)->biteGrabDamageRepetitions);
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (c->anim.finished && (animIs(e, "ChargeBite") || animIs(e, "BiteAntic")))
			play(e, "ChargeBiteLoop"); // (Animator.CurrentAnimationName)
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted && t)
			playerInterruptBigBiteGrab(t);
		break;
	}
}

// JumperGrabber.StateBiteGrabRecovery: a hop back off its victim (Mouser's: from where the player let go; the
// mother mouser's: straight back to idle)
static void jumperStateBiteGrabRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	if (isMotherMouser(e)) {
		if (step == STEP_TICK)
			changeState(e, s, ENEMY_IDLE);
		return;
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		moveInDirection(e, (float)charHValue(c), 0, c->cls->walkSpeed, 0, false);
		c->speed.z = F(e)->jumpVerticalSpeed;
		play(e, F(e)->grabRecoveryAnim);
		if (e->target) { // (Mouser's, after)
			c->obj.pos = e->target->smallBiteEndGrabPosition;
			charRepositionOutsideWalls(c, s);
		}
		break;
	case STEP_TICK:
		if (isOnGround(e))
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

// Mouser.StateCharge: a run at its target, leaping to bite when close (the mother mouser doesn't leap)
static void mouserStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = mouserChargeAttack(e);
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->affectedByPassiveSpeed = false;
		if (!e->isRunInCharge)
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		startAttack(e, s);
		if (e->isRunInCharge)
			play(e, c->currentAttack->animLoop);
		c->hasAttackLoopTimer = false;
		break;
	case STEP_TICK: {
		if (!animIs(e, c->currentAttack->anim) || c->anim.finished || e->isRunInCharge)
			moveInDirection(e, (float)charHValue(c), 0, c->cls->runSpeed, c->cls->runAcceleration, true);
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (e->isRunInCharge)
			for (int i = 0; i < s->playerCount; i++) {
				Player* p = s->players[i];
				if (p->c.obj.active && playerCanBeAttacked(p) && distSq2D(pos(e), p->c.obj.pos) < e->chargeBiteJumpMinDistSqr)
					setTarget(e, s, p);
			}
		if (e->target && animIs(e, "Charge") && charIsFacing(c, &e->target->c.obj) &&
		    distSq2D(pos(e), e->target->c.obj.pos) < e->chargeBiteJumpMinDistSqr) {
			float val = e->target->c.obj.pos.y - pos(e).y;
			if (rangeIsWithin(c->currentAttack->depth, val)) {
				c->speed.z = f->chargeBiteJumpVerticalSpeed;
				play(e, "ChargeBite");
				break;
			}
		}
		if (animIs(e, "ChargeBite")) {
			if (isOnGround(e) && f->chargeBiteJumpVerticalSpeed > 0) {
				c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
				play(e, "JumpImpact");
				spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			} else if (c->anim.finished) {
				c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
				play(e, "ChargeEnd");
			}
		} else if (c->anim.finished && (animIs(e, "JumpImpact") || animIs(e, "ChargeEnd"))) {
			onAttackEnd(e, s);
			break;
		}
		if (charHasCollidedWithPlayfieldOnX(c) || (c->col.camera.x != 0 && signi(c->col.camera.x) != charHValue(c)))
			onAttackEnd(e, s);
		break;
	}
	case STEP_DESTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		enemyStopAttack(c, s, false);
		if (e->isRunInCharge) {
			e->isRunInCharge = false;
			e->hasDoneRunInCharge = true;
		}
		break;
	}
}

// Mouser.StateHopIn (the MouserHopIn spawn): from off screen it hops in to a spot inside it, then waits
static void mouserStateHopIn(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		e->seekDestinationResetOnLand = false;
		play(e, getIdleAnim(c));
		c->shadowVisible = true; // (ToggleShadow(HasShadow))
		Rect z = sceneScreenZone(s);
		repositionForRunIn(e, s);
		float num = F(e)->runInDistanceInstance > 0 ? F(e)->runInDistanceInstance : F(e)->runInDistance;
		setSeekDestination(e, true, !c->obj.flipped ? (float)z.x + num : (float)(z.x + z.w) - num, pos(e).y);
		e->hopInInitialPositionX = pos(e).x;
		e->hopInInitialFacingRight = !c->obj.flipped;
		charSetBodyEnabled(c, s, true);
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->collideWithBoundaryX = false;
		c->collisionMask &= ~COL_CAMERA;
		setTarget(e, s, NULL);
		break;
	}
	case STEP_TICK: {
		float mx, my;
		mouserHandleSeekMovement(e, s, dt, &mx, &my);
		if (e->hasSeekDestination &&
		    ((e->hopInInitialFacingRight && pos(e).x > e->hopInInitialPositionX) ||
		     (!e->hopInInitialFacingRight && pos(e).x < e->hopInInitialPositionX)) &&
		    animIs(e, getIdleAnim(c)))
			changeState(e, s, ENEMY_PENDING);
		break;
	}
	case STEP_DESTRUCTOR:
		c->collideWithBoundaryX = true;
		c->collisionMask |= COL_CAMERA;
		break;
	}
}

// MotherMouser.SpawnMouser: one of its mousers out of its mouth (on screen, or not at all), in the fight
static void motherMouserSpawnMouser(Enemy* e, Scene* s, Vec3 p, bool flipped)
{
	Enemy* m = (Enemy*)sceneSpawnPooled(s, F(e)->mouserSpawnPool, p);
	if (!m)
		return;
	m->creator = e;
	charRepositionOutsideWalls(&m->c, s);
	if (m->c.obj.vt->updateVisibility) // (RecomputeVisibleAudibleOnScreen)
		m->c.obj.vt->updateVisibility(&m->c.obj, s);
	if (!m->c.obj.visibleOnScreen) {
		sceneSetActive(s, &m->c.obj, false); // ("spawned outside the screen: Force Despawn")
		return;
	}
	enemySetRank(m, s, e->rank); // (survival: its mother's rank)
	m->trigger = TRIG_CAMERA_VIEW;
	m->strategy = STRAT_WAIT;
	charSetFlipped(&m->c, flipped);
	if (e->spawnedMouserCount < (int)(sizeof(e->spawnedMousers) / sizeof(e->spawnedMousers[0])))
		e->spawnedMousers[e->spawnedMouserCount++] = m;
	e->lifetimeSpawnedMouserCount++;
	if (s->currentCameraBlock)
		camBlockAddToWave((CamBlock*)s->currentCameraBlock, &m->c.obj);
}

// MotherMouser.AnimationMessageReceived "Spawn": a mouser at its mouth (its first anchor)
static void motherMouserOnSpawnEvent(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const AnimSet* set = c->anim.set;
	float ax = 0, ay = 0;
	const TanmFrame* fr = &set->frames[animatorFrame(&c->anim)];
	if (fr->anchorCount > 0) {
		ax = (float)set->anchors[fr->anchorFirst].x;
		ay = (float)set->anchors[fr->anchorFirst].y;
	}
	Vec3 p = { pos(e).x + (!c->obj.flipped ? ax : -ax), pos(e).y + 0.001f, pos(e).z - ay };
	motherMouserSpawnMouser(e, s, p, c->obj.flipped);
}

// MotherMouser.StateSpawnMouser: its spawn animation, once per mouser
static void motherMouserStateSpawnMouser(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		e->mousersLeftToSpawn = sceneMultiplayerInt(s, F(e)->mousersToSpawn);
		play(e, "Spawn");
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			e->mousersLeftToSpawn--;
			if (e->mousersLeftToSpawn > 0)
				animatorReplay(&c->anim);
			else
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
}

// EnemySpawn.StateAppear (the Appear spawn): its appearing animation, then it waits
static void stateAppear(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charSetBodyEnabled(c, s, true);
		play(e, F(e)->appearAnimation);
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_PENDING);
		break;
	}
}

static bool jumperRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:                 mouserStateIdle(e, s, step, dt); return true;
	case ENEMY_SEEKING:              mouserStateSeeking(e, s, step, dt); return true;
	case ENEMY_ATTACK_DEFAULT:
		if (isMotherMouser(e))
			motherMouserStateAttackDefault(e, s, step, dt);
		else
			jumperStateAttackDefault(e, s, step, dt);
		return true;
	case JUMPER_BITE_GRAB:
		if (isMotherMouser(e))
			motherMouserStateBiteGrab(e, s, step, dt);
		else
			jumperStateBiteGrab(e, s, step, dt);
		return true;
	case JUMPER_BITE_GRAB_RECOVERY:  jumperStateBiteGrabRecovery(e, s, step, dt); return true;
	case MOUSER_CHARGE:              mouserStateCharge(e, s, step, dt); return true;
	case MOUSER_HOP_IN:              mouserStateHopIn(e, s, step, dt); return true;
	case MOTHER_MOUSER_SPAWN_MOUSER: // (RAT_SPAWN)
		if (isMotherMouser(e)) {
			motherMouserStateSpawnMouser(e, s, step, dt);
			return true;
		}
		if (isRat(e)) {
			ratStateSpawn(e, s, step, dt);
			return true;
		}
		break;
	case RAT_IN_STAMPEDE:
		if (isRat(e)) {
			ratStateInStampede(e, s, step, dt);
			return true;
		}
		break;
	case ENEMY_KO:
		if (isRat(e)) {
			ratStateKO(e, s, step, dt);
			return true;
		}
		break;
	}
	return false;
}
