// FootElite: a Foot soldier that can't be knocked down. Hurt, it jumps back throwing three sais; landed, it may
// vanish and reappear at a free waiting spot around its target. Included at the end of enemy.c.

enum { ELITE_TELEPORT_OUT = 40, ELITE_TELEPORT_IN, ELITE_JUMP_ATTACK };

static bool isElite(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_ELITE; }

static void eliteStateTeleportOut(Enemy* e, Scene* s, int step)
{
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		charResetSpeed(c);
		play(e, "Elitevanish");
	} else if (step == STEP_TICK && c->anim.finished) {
		changeState(e, s, ELITE_TELEPORT_IN);
	}
}

// The waiting spot around a player nearest it at the player's floor height (its free ones, for it)
static bool eliteTeleportSpot(Enemy* e, Scene* s, Vec3* out)
{
	float best = 3.4028235e38f;
	bool found = false;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = s->players[k];
		CombatRing* r = &p->ring;
		for (int i = 0; i < (int)(sizeof(r->slots) / sizeof(r->slots[0])); i++) {
			const CombatRingSlot* slot = &r->slots[i];
			if (slot->type != SLOT_WAIT || slotIsBlockedFor(slot, s, e))
				continue;
			Vec3 v = slotPosition(slot, s, e);
			float dx = v.x - p->c.obj.pos.x, dy = v.y - p->c.obj.pos.y, dz = v.z - p->c.obj.pos.z;
			float d = dx * dx + dy * dy + dz * dz;
			uint16_t flags = 0;
			bool empty = false;
			int16_t h = physicsFindFloor(s->map, e->c.box, v.x, v.y, &flags, &empty);
			if (d < best && (float)h == p->c.floorHeight) {
				best = d;
				*out = v;
				found = true;
			}
		}
	}
	return found;
}

static void eliteStateTeleportIn(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		e->cls.canBeGrabbed = false;
		c->canDoDamage = false;
		c->localTimer = F(e)->teleportInDelay;
		break;
	case STEP_TICK:
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (!(c->localTimer <= 0))
				break;
			Vec3 v;
			if (eliteTeleportSpot(e, s, &v)) { // (TeleportTo)
				c->obj.pos = v;
				sceneInvalidate(s, &c->obj);
			}
			play(e, "Eliteappear");
			c->canBeHurt = true;
			e->cls.canBeGrabbed = true;
			c->canDoDamage = true;
		} else if (c->anim.finished) {
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
}

static void eliteStateJumpAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->specialAttack;
		c->speed = (Vec3){ f->jumpHorizontalImpulse.speed * (float)(-charHValue(c)), 0, f->jumpVerticalSpeed };
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->jumpGravityAcceleration };
		play(e, "JumpUp");
		c->localTimer = f->kunaiThrowAttackDelayAfterJump;
		c->canBeHurt = false;
		c->isWaitingForCollisionUpdate = true;
		c->collisionMask |= COL_CAMERA;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0 && animIs(e, "JumpUp")) {
			c->canBeHurt = true;
			play(e, c->currentAttack->anim);
		}
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (c->anim.finished && animIs(e, c->currentAttack->anim)) {
			play(e, "JumpFall");
		} else if (charIsOnGround(c)) {
			e->hasTeleportTimer = false;
			if (sceneRandomDouble(s, "FootElite.StateJumpAttack") < (double)f->teleportChance) {
				e->attackCooldownTimer = f->teleportOutDelay;
				e->distanceCheckTimer = f->teleportOutDelay;
				e->hasTeleportTimer = true;
				e->teleportTimer = f->teleportOutDelay;
			}
			changeState(e, s, ENEMY_LAND);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->collisionMask &= (uint16_t)~COL_CAMERA; // (not in survival)
		break;
	}
}

// FootElite's states and its overrides of EnemySpawn's (true: handled)
static bool eliteRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK && e->hasTeleportTimer) {
			e->teleportTimer -= dt;
			if (e->teleportTimer <= 0) {
				changeState(e, s, ELITE_TELEPORT_OUT);
				return true;
			}
		} else if (step == STEP_DESTRUCTOR) {
			e->hasTeleportTimer = false;
		}
		return false;
	case ENEMY_LAND: // (after the base's: the same)
		if (step == STEP_TICK && e->hasTeleportTimer)
			e->teleportTimer -= dt;
		return false;
	case ENEMY_HURT:
		if (step == STEP_TICK && !charIsFrozen(c) && !c->hasStartedHitReaction && !isKO(e)) {
			changeState(e, s, ELITE_JUMP_ATTACK);
			return true;
		}
		return false;
	case ELITE_TELEPORT_OUT:
		eliteStateTeleportOut(e, s, step);
		return true;
	case ELITE_TELEPORT_IN:
		eliteStateTeleportIn(e, s, step, dt);
		return true;
	case ELITE_JUMP_ATTACK:
		eliteStateJumpAttack(e, s, step, dt);
		return true;
	}
	return false;
}
