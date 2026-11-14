// StoneWarrior (an EnemySpawn): a heavy that can't be grabbed, punches up close and charges at its target from
// afar (or comes charging in onto the screen). StoneWarriorGrenadier: one that, from a wait slot, lobs a grenade or
// charges (by weight). FootDynamite (a FootBasic): it lobs dynamite at its target from a wait slot, and punches if
// a player comes close. Their teleports are survival-only. Included at the end of enemy.c.

enum { SW_CHARGE = 40, SW_CHARGE_RECOVERY, SW_TELEPORT_OUT, SW_TELEPORT_WAIT, SW_TELEPORT_IN, SW_GRENADE_THROW };
enum { DYNAMITE_BOMB_THROW = 40 };

static bool isStoneWarrior(const Enemy* e)
{
	return F(e)->kind == ENEMY_STONE_WARRIOR || F(e)->kind == ENEMY_STONE_WARRIOR_GRENADIER;
}
static bool isGrenadier(const Enemy* e) { return F(e)->kind == ENEMY_STONE_WARRIOR_GRENADIER; }
static bool isDynamite(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_DYNAMITE; }
// (the throwers: their attack from a wait slot, their throw's aim)
static bool isWaitThrower(const Enemy* e) { return isGrenadier(e) || isDynamite(e); }

// GetJumpPeakAnim / GetLandAnim (StoneWarrior's, leaping from a lava pit: its own)
static const char* jumpPeakAnimOf(const Enemy* e)
{
	if (isStoneWarrior(e) && e->strategy == STRAT_STONE_WARRIOR_JUMP_FROM_PIT)
		return "Spawnfromlava";
	return F(e)->jumpPeakAnim;
}

static const char* landAnimOf(const Enemy* e)
{
	if (isStoneWarrior(e) && e->strategy == STRAT_STONE_WARRIOR_JUMP_FROM_PIT)
		return "Spawnlandfromlava";
	return F(e)->landAnim;
}

// StoneWarrior.StateJumpToPosition: leaping from a lava pit, it opens the nearest closed one
static void swOpenNearestLavaPit(Enemy* e, Scene* s)
{
	float best = 3.4028235e38f;
	Hazard* pit = NULL;
	for (int i = 0; i < s->objectCount; i++) { // (GetGameObjectsOfType<LavaPit>)
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_HAZARD || !((Hazard*)o)->data->isLavaPit)
			continue;
		float dx = pos(e).x - o->pos.x, dy = pos(e).y - o->pos.y, dz = pos(e).z - o->pos.z;
		float d2 = dx * dx + dy * dy + dz * dz;
		if (o->active && !hazardLavaPitIsOpen((Hazard*)o) && d2 < best) {
			best = d2;
			pit = (Hazard*)o;
		}
	}
	if (pit)
		hazardLavaPitOpen(pit, s);
}

// StoneWarrior.Reset (StoneWarriorGrenadier's, FootDynamite's after)
static void swReset(Enemy* e, Scene* s)
{
	Character* c = C(e);
	if (isStoneWarrior(e)) {
		e->defaultAttack = e->meleeAttack;
		e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
		e->swIsRunInCharge = false;
		teleporterSetTimer(e, sceneRandomFloat(s, "StoneWarrior.Reset", 2, 3)); // (TeleportCooldownInitial)
	} else { // FootDynamite.Reset: its melee's reach
		e->currentAttackReach = charGetAttackReach(c, e->meleeAttack);
	}
	if (isWaitThrower(e)) {
		e->defaultAttack = e->swThrowAttack;
		e->swHasThrown = false;
	}
}

static bool swNeedsToken(const Enemy* e)
{
	if (isStoneWarrior(e))
		return !e->swIsRunInCharge;
	return e->strategy != STRAT_RUN_IN_DYNAMITE; // (FootDynamite)
}

// GetSlotTypesToRequest (0: none) and GetSlotTypesToRequestWhenFails
// (FootDynamite in How To Play, allowed to attack: an attack slot for its one bomb, then none)
static int swSlotTypes(const Enemy* e)
{
	if (isDynamite(e) && e->htpActive && e->htpCanAttack)
		return e->htpPerformedAttack ? 0 : SLOT_ATTACK;
	return e->target ? SLOT_WAIT : 0;
}
static int swSlotTypesWhenFails(const Enemy* e) { return isGrenadier(e) && e->target ? SLOT_ATTACK : 0; }

// (TryStartAttack, after EnemySpawn's: from a wait slot, with a token)
static bool swTryStartAttackWait(Enemy* e, bool priority)
{
	return isReadyToAttack(e) && e->slot && !e->htpActive && e->slot->type == SLOT_WAIT && requestSlotToken(e, priority);
}

// StoneWarriorGrenadier's pick: a charge or a grenade, by weight
static void grenadierPick(Enemy* e, Scene* s, const char* site)
{
	const LvlEnemyFields* f = F(e);
	float num = (float)(f->weightCharge + f->weightThrowGrenade);
	if (num > 0 && (float)sceneRandomDouble(s, site) < (float)f->weightCharge / num)
		changeState(e, s, SW_CHARGE);
	else
		changeState(e, s, SW_GRENADE_THROW);
}

// SelectDefaultAttackState (true: handled; EnemySpawn's otherwise)
static bool swSelectDefaultAttackState(Enemy* e, Scene* s)
{
	if (!isWaitThrower(e) || !e->slot || e->slot->type != SLOT_WAIT || !e->target)
		return false;
	if (isDynamite(e))
		changeState(e, s, DYNAMITE_BOMB_THROW);
	else
		grenadierPick(e, s, "StoneWarriorGrenadier.SelectDefaultAttackState");
	return true;
}

// StoneWarrior.TryRangedAttack (StoneWarriorGrenadier's: the charge or the grenade)
static bool swTryRangedAttack(Enemy* e, Scene* s)
{
	if (!isReadyToAttack(e) || !e->slot || !e->c.obj.visibleOnScreen || !e->target)
		return false;
	Vec3 p = pos(e), t = e->target->c.obj.pos;
	float min = F(e)->chargeMinimumDistance;
	if (!(dist2(p.x, p.y, t.x, t.y) > min * min) || !requestSlotToken(e, false))
		return false;
	if (isGrenadier(e))
		grenadierPick(e, s, "StoneWarriorGrenadier.TryRangedAttack");
	else
		changeState(e, s, SW_CHARGE);
	return true;
}

// StoneWarrior.DoRunInCharge: straight into its charge, then EnemySpawn's (placed off screen, shown)
static void swDoRunInCharge(Enemy* e, Scene* s)
{
	e->swIsRunInCharge = true;
	changeState(e, s, SW_CHARGE);
	repositionForRunIn(e, s);
	charSetBodyEnabled(&e->c, s, true);
	e->c.anim.visible = true;
	e->c.shadowVisible = true;
}

// GetProjectileSpawnDirection: at its target (else ahead), lobbed
static Vec3 swThrowDirection(const Enemy* e)
{
	const Character* c = &e->c;
	if (!e->target)
		return (Vec3){ (float)charHValue(c), 0, 1 };
	Vec3 sp = charProjectileSpawnPosition(c);
	float dx = e->target->c.obj.pos.x - sp.x, dy = e->target->c.obj.pos.y - sp.y;
	normalize(&dx, &dy);
	return (Vec3){ dx, dy, 1 };
}

static void swStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->currentAttack = e->specialAttack;
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->affectedByPassiveSpeed = false;
		if (e->swIsRunInCharge)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		startAttack(e, s);
		if (e->swIsRunInCharge)
			play(e, c->currentAttack->animLoop);
		c->hasAttackLoopTimer = false;
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		if ((c->anim.finished && animIs(e, c->currentAttack->anim)) || e->swIsRunInCharge) {
			float vx = 0, vy = 0;
			if (e->swIsRunInCharge) {
				vx = (float)charHValue(c);
			} else {
				Player* t = e->target;
				if (!t || (t->c.obj.pos.x == pos(e).x && t->c.obj.pos.y == pos(e).y)) {
					changeState(e, s, SW_CHARGE_RECOVERY);
					break;
				}
				charFaceObject(c, &t->c.obj);
				vx = t->c.obj.pos.x - pos(e).x;
				vy = t->c.obj.pos.y - pos(e).y;
				float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy)); // (Vector2.Normalize)
				vx *= inv;
				vy *= inv;
				const float pi = 3.14159265358979323846f;
				float a = vec2Angle(vx, vy);
				float m = pi / 180.0f * F(e)->triChargeMaxAngle;
				if (isFacingRight(e)) {
					if (a > m && a < pi)
						a = m;
					else if (a < pi * 2.0f - m && a > pi)
						a = pi * 2.0f - m;
				} else {
					a = parisClamp(a, pi - m, pi + m);
				}
				vec2FromAngle(a, &vx, &vy);
			}
			float sp = c->cls->runSpeed;
			c->speed = (Vec3){ sp * vx, sp * vy, 0 };
			c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		}
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (!(c->collisionMask & COL_CAMERA)) {
			if (isFullyOnScreen(e, s))
				c->collisionMask |= COL_CAMERA;
		} else if (c->localTimer == 0) {
			if (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c) || c->col.camera.x != 0)
				c->localTimer = dt;
			else if ((!e->target || !charIsFacing(c, &e->target->c.obj)) && !e->swIsRunInCharge)
				c->localTimer = F(e)->chargeStopDelay;
		}
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, SW_CHARGE_RECOVERY);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			c->collisionMask |= COL_CAMERA;
		c->cvt->stopAttack(c, s, false);
		e->swIsRunInCharge = false;
		break;
	}
}

static void swStateChargeRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Chargestop");
		if (c->col.camera.x != 0)
			c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, 0 };
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

// StoneWarriorGrenadier.StateGrenadeThrowAttack / FootDynamite.StateBombThrowAttack: interrupted before letting go,
// it gives up its token, slot and target, and drops what it held as it is
static void swStateThrow(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->swThrowAttack;
		e->swHasThrown = false;
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted && !e->swHasThrown) {
			if (e->target)
				ringReleaseToken(ring(e->target), e, true);
			enemyReleaseCurrentSlot(e, s);
			setTarget(e, s, NULL);
			onAnimationEvent(c, s, "Shoot");
		}
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// The three's states and their overrides of EnemySpawn's (true: handled)
static bool swRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
	case ENEMY_SEEKING:
		// (StoneWarriorGrenadier, FootDynamite: a quick punch first)
		if (step == STEP_TICK && isWaitThrower(e) && tryQuickMeleeAttack(e, s, e->target)) {
			changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
			return true;
		}
		if (st == ENEMY_IDLE)
			stateIdle(e, s, step, dt);
		else
			stateSeeking(e, s, step, dt);
		// (its ranged attack, else CheckSurvivalBehaviors: its teleport)
		if (step == STEP_TICK && isStoneWarrior(e) && (c->stateChanged || !swTryRangedAttack(e, s)))
			teleporterCheck(e, s, SW_TELEPORT_OUT);
		return true;
	case ENEMY_ROAMING: // (StoneWarrior.StateRoaming: CheckSurvivalBehaviors first, then EnemySpawn's)
		if (isStoneWarrior(e) && step == STEP_TICK)
			teleporterCheck(e, s, SW_TELEPORT_OUT);
		return false;
	case ENEMY_GET_UP:
		if (!isStoneWarrior(e))
			return false;
		stateGetUp(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			c->hasArmor = true;
		else if (step == STEP_DESTRUCTOR)
			c->hasArmor = false;
		return true;
	case ENEMY_KO:
		if (!isStoneWarrior(e))
			return false;
		stateKO(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			charStopAnimation(c);
			charSetBodyEnabled(c, s, false);
		} else if (step == STEP_DESTRUCTOR) {
			charSetBodyEnabled(c, s, true);
		}
		return true;
	case SW_CHARGE: // (DYNAMITE_BOMB_THROW)
		if (isDynamite(e))
			swStateThrow(e, s, step, dt);
		else
			swStateCharge(e, s, step, dt);
		return true;
	case SW_CHARGE_RECOVERY:
		if (!isStoneWarrior(e))
			return false;
		swStateChargeRecovery(e, s, step, dt);
		return true;
	case SW_TELEPORT_OUT:
		if (!isStoneWarrior(e))
			return false;
		teleporterStateOut(e, step, "Teleportout", false);
		if (step == STEP_TICK && e->teleOutDone)
			changeState(e, s, SW_TELEPORT_WAIT);
		return true;
	case SW_TELEPORT_WAIT:
		if (!isStoneWarrior(e))
			return false;
		teleporterStateWait(e, step, dt);
		if (step == STEP_TICK && e->teleWaitDone)
			changeState(e, s, SW_TELEPORT_IN);
		return true;
	case SW_TELEPORT_IN: // (then straight into its jump to position)
		if (!isStoneWarrior(e))
			return false;
		teleporterStateIn(e, s, step, "Teleportin", "Teleportout");
		if (step == STEP_CONSTRUCTOR)
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		else if (step == STEP_TICK)
			changeState(e, s, ENEMY_JUMP_TO_POSITION);
		else if (step == STEP_DESTRUCTOR) // (TeleportCooldown)
			teleporterSetTimer(e, sceneRandomFloat(s, "StoneWarrior.StateTeleportIn", 3, 4));
		return true;
	case SW_GRENADE_THROW:
		if (!isGrenadier(e))
			return false;
		swStateThrow(e, s, step, dt);
		return true;
	}
	return false;
}
