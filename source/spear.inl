// FootSpear: a Foot soldier whose spear hurts whenever it idles, roams or seeks; far from its target it lines up and
// charges across (bouncing off a wall, dizzy), and a player its spear pokes gets jabbed. Included at the end of
// enemy.c.

enum { SPEAR_MOVE_TO_CHARGE = 40, SPEAR_CHARGE, SPEAR_CHARGE_BOUNCE, SPEAR_POKE_ATTACK };

static bool isSpear(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_SPEAR; }

// SetupSpearAlwaysHurt: its idle spear's damage (specialAttack3)
static void spearSetupAlwaysHurt(Enemy* e) { e->c.currentAttackDamage = damageInfoGenerate(e->specialAttack3, &e->c.obj); }

static float spearChargeMinDistSqr(const Enemy* e) { return F(e)->chargeMinimumDistance * F(e)->chargeMinimumDistance; }

// FootSpear.Reset (after the rest)
static void spearReset(Enemy* e) { e->isRunInCharge = false; }

// FootSpear.NeedsTokenToAttack's part
static bool spearNeedsToken(const Enemy* e) { return !e->isRunInCharge && e->c.state != SPEAR_POKE_ATTACK; }

// FootSpear.DoRunInCharge: straight into its charge, then EnemySpawn's (CanCharge): placed off screen, shown
static void spearDoRunInCharge(Enemy* e, Scene* s)
{
	e->isRunInCharge = true;
	changeState(e, s, SPEAR_CHARGE);
	repositionForRunIn(e, s);
	charSetBodyEnabled(&e->c, s, true);
	e->c.anim.visible = true;
	e->c.shadowVisible = true;
}

static bool spearCanCharge(Enemy* e, Scene* s)
{
	return isReadyToAttack(e) && e->slot && e->target && e->c.obj.visibleOnScreen &&
	       dist2(pos(e).x, pos(e).y, e->target->c.obj.pos.x, e->target->c.obj.pos.y) > spearChargeMinDistSqr(e) &&
	       requestSlotToken(e, false);
}

static void spearStateMoveToCharge(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->specialAttack;
		spearSetupAlwaysHurt(e);
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK: {
		Player* t = e->target;
		if (!t || charIsDead(&t->c) || t->c.cvt->isInStateKO(&t->c)) {
			onAttackEnd(e, s);
			break;
		}
		float n = t->c.obj.pos.y - pos(e).y;
		charFaceObject(c, &t->c.obj);
		uint16_t f = 0;
		physicsHeightAt(s->map, pos(e).x, pos(e).y + 8.0f * signf(n), &f);
		if (f & 0x0200) { // (PIT)
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		moveInDirection(e, 0, signf(n), c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
		if (rangeIsWithin(c->currentAttack->depth, n)) {
			c->wasStateInterrupted = false;
			changeState(e, s, SPEAR_CHARGE);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted)
			c->cvt->stopAttack(c, s, false);
		else
			c->currentAttackDamage.valid = false;
		break;
	}
}

static void spearStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->specialAttack;
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->collideWithBoundaryX = false;
		c->affectedByPassiveSpeed = false;
		if (e->isRunInCharge) {
			c->collisionMask &= (uint16_t)~COL_CAMERA;
			uint16_t f = 0;
			physicsHeightAt(s->map, pos(e).x, pos(e).y, &f);
			e->spearDelayRunInGravity = (f & 0x0200) != 0;
			if (e->spearDelayRunInGravity) {
				c->accel.z = 0;
				c->maxSpeed.z = 0;
			}
		} else {
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		}
		charStartAttack(c, s, c->currentAttack, HOMING_NORMAL, true);
		if (e->isRunInCharge)
			play(e, c->currentAttack->animLoop);
		c->hasAttackLoopTimer = false;
		break;
	case STEP_TICK:
		if (e->spearDelayRunInGravity) {
			uint16_t f = 0;
			physicsHeightAt(s->map, pos(e).x, pos(e).y, &f);
			e->spearDelayRunInGravity = (f & 0x0200) != 0;
			if (!e->spearDelayRunInGravity) {
				c->accel.z = charGravityAccel(c);
				c->maxSpeed.z = charGravityMax(c);
			}
		}
		if ((c->anim.finished && animIs(e, c->currentAttack->anim)) || e->isRunInCharge)
			moveInDirection(e, 1.0f * (float)charHValue(c), 0, c->cls->runSpeed, c->cls->runAcceleration, true);
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (!(c->collisionMask & COL_CAMERA)) {
			if (isFullyOnScreen(e, s))
				c->collisionMask |= COL_CAMERA;
		} else if (charHasCollidedWithPlayfieldOnX(c) || (c->col.camera.x != 0 && signi(c->col.camera.x) != charHValue(c))) {
			changeState(e, s, SPEAR_CHARGE_BOUNCE);
		}
		break;
	case STEP_DESTRUCTOR:
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			c->collisionMask |= COL_CAMERA;
		c->collideWithBoundaryX = true;
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		c->cvt->stopAttack(c, s, false);
		e->isRunInCharge = false;
		break;
	}
}

static void spearStateChargeBounce(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		scenePlaySound(s, f->chargeBounceSound);
		play(e, "SpearBounce");
		c->speed = (Vec3){ f->chargeBounceDisplacement.speed * (float)(-charHValue(c)), 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ f->chargeBounceDisplacement.deceleration, 0, charGravityAccel(c) };
		c->localTimer = 0;
		break;
	case STEP_TICK:
		if (fabsf(c->speed.x) < 10 && animIs(e, "SpearBounce")) {
			play(e, "SpearDizzy");
			c->localTimer = f->chargeBounceDizzyDuration;
		}
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				applyNormalAttackCooldown(e, s);
				changeState(e, s, ENEMY_IDLE);
			}
		}
		break;
	}
}

static void spearStatePokeAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR)
		c->currentAttack = e->specialAttack2;
	baseStateAttack(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR && c->hasEquip && c->equip.set) {
		// The poke's slash, at the spear's first anchor (Vector2.To3D, facing the way it does)
		const TanmFrame* fr = &c->equip.set->frames[animatorFrame(&c->equip)];
		float ax = 0, ay = 0;
		if (fr->anchorCount > 0) {
			const TanmAnchor* an = &c->equip.set->anchors[fr->anchorFirst];
			ax = (float)an->x;
			ay = (float)an->y;
		}
		Vec3 v = { pos(e).x + (isFacingRight(e) ? ax : -ax), pos(e).y, pos(e).z - ay };
		FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ v.x, v.y + 0.1f, v.z });
		if (fx) {
			fxPlay(fx, "Horizontalslicefx");
			fx->obj.flipped = c->obj.flipped;
		}
	}
}

// FootSpear's states and its overrides of EnemySpawn's (true: handled)
static bool spearRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_CONSTRUCTOR) {
			spearSetupAlwaysHurt(e);
		} else if (step == STEP_TICK && spearCanCharge(e, s)) {
			changeState(e, s, SPEAR_CHARGE);
			return true;
		} else if (step == STEP_DESTRUCTOR) {
			c->currentAttackDamage.valid = false;
		}
		return false;
	case ENEMY_ROAMING:
		if (step == STEP_CONSTRUCTOR)
			spearSetupAlwaysHurt(e);
		else if (step == STEP_DESTRUCTOR)
			c->currentAttackDamage.valid = false;
		return false;
	case ENEMY_SEEKING:
		if (step == STEP_CONSTRUCTOR) {
			spearSetupAlwaysHurt(e);
		} else if (step == STEP_TICK && !c->stateChanged && spearCanCharge(e, s)) {
			changeState(e, s, SPEAR_MOVE_TO_CHARGE);
			return true;
		} else if (step == STEP_DESTRUCTOR) {
			c->currentAttackDamage.valid = false;
		}
		return false;
	case SPEAR_MOVE_TO_CHARGE:
		spearStateMoveToCharge(e, s, step, dt);
		return true;
	case SPEAR_CHARGE:
		spearStateCharge(e, s, step, dt);
		return true;
	case SPEAR_CHARGE_BOUNCE:
		spearStateChargeBounce(e, s, step, dt);
		return true;
	case SPEAR_POKE_ATTACK:
		spearStatePokeAttack(e, s, step, dt);
		return true;
	}
	return false;
}

// FootSpear.OnAttackOutcome (after Character's): its spear poked someone
static void spearOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	if (r->valid && r->victim && r->result == RESULT_POKE_TRIGGERED)
		changeState(e, s, SPEAR_POKE_ATTACK);
}
