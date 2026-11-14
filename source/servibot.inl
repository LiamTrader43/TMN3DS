// Servibot: a robot that shoots from within its range and blocks everything (CanAlwaysBlock) until it's hurt or
// knocked over; knocked over it lies flipped and vulnerable a while, then flips back. Hit while blocking, it teleports
// to a free attack (or wait) slot by a player soon after. Included at the end of enemy.c.

enum { SB_TELEPORT_OUT = 40, SB_TELEPORT_WAIT, SB_TELEPORT_IN, SB_VULNERABLE, SB_VULNERABLE_GET_UP };

static bool isServibot(const Enemy* e) { return F(e)->kind == ENEMY_SERVIBOT; }

// Servibot.Reset (after EnemySpawn's)
static void servibotReset(Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	e->defaultAttack = e->sbShootAttack;
	e->currentAttackReach = (Rect){ 0, 0, (int)f->shootRange.max, 1 };
	e->sbCanAlwaysBlock = true;
	e->sbVulnerabilityTimer = 0;
	e->sbHasTeleportTimer = false;
}

// Servibot.Tick (after EnemySpawn's)
static void servibotTick(Enemy* e, Scene* s, float dt)
{
	if (e->sbHasTeleportTimer)
		e->sbTeleportTimer -= dt;
	if (isFullyOnScreen(e, s))
		e->c.collisionMask |= COL_CAMERA;
}

static bool sbTeleportReady(const Enemy* e) { return e->sbHasTeleportTimer && e->sbTeleportTimer <= 0; }

// Servibot.TryRangedAttack
static bool servibotTryRangedAttack(Enemy* e, Scene* s)
{
	if (!isReadyToAttack(e) || !e->slot || !e->c.obj.visibleOnScreen || !e->target)
		return false;
	const LvlEnemyFields* f = F(e);
	Vec3 p = pos(e), t = e->target->c.obj.pos;
	float d = dist2(p.x, p.y, t.x, t.y);
	if (rangeIsWithin(e->sbShootAttack->depth, t.y - p.y) && d > f->shootRange.min * f->shootRange.min &&
	    d < f->shootRange.max * f->shootRange.max && requestSlotToken(e, false)) {
		selectDefaultAttackState(e, s);
		return true;
	}
	return false;
}

// Servibot.OnAttackBlock (after Character's): a knockdown flips it over; anything else and it'll teleport away
static void servibotOnAttackBlock(Enemy* e, Scene* s, AttackResult* r)
{
	if (isKO(e))
		return;
	if (r->damage.isKnockdown) {
		r->result = RESULT_BLOCKED;
		e->c.pendingHit = *r;
		changeState(e, s, SB_VULNERABLE);
	} else {
		e->sbHasTeleportTimer = true;
		e->sbTeleportTimer = 0.5f;
	}
}

// Servibot.OnKnockdownFallEnd: still vulnerable, it lies there; else it flips back
static void servibotOnKnockdownFallEnd(Enemy* e, Scene* s)
{
	changeState(e, s, e->sbVulnerabilityTimer > 0 ? SB_VULNERABLE : SB_VULNERABLE_GET_UP);
}

// Servibot.StateTeleportIn's spot: the nearest free attack slot (else wait slot) by a player, on their floor
static bool sbTeleportSpot(Enemy* e, Scene* s, Vec3* out)
{
	float best = 3.4028235e38f;
	bool found = false;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		CombatRing* r = ring(p);
		for (int pass = 0; pass < 2; pass++) {
			if (pass == 1 && found)
				break;
			int type = pass == 0 ? SLOT_ATTACK : SLOT_WAIT;
			for (int k = 0; k < 7; k++) {
				const CombatRingSlot* sl = &r->slots[k];
				if (sl->type != type || slotIsBlockedFor(sl, s, e))
					continue;
				Vec3 v = slotPosition(sl, s, e);
				Vec3 pp = p->c.obj.pos;
				float d = (v.x - pp.x) * (v.x - pp.x) + (v.y - pp.y) * (v.y - pp.y) + (v.z - pp.z) * (v.z - pp.z);
				int16_t h = physicsFloorHeight(s->map, e->c.box, v.x, v.y); // (RigidBody.FindFloorHeight3D)
				if (d < best && (float)h == p->c.floorHeight) {
					best = d;
					*out = v;
					found = true;
				}
			}
		}
	}
	return found;
}

static void sbStateTeleportOut(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, "Phaseout");
		e->sbHasTeleportTimer = false;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			animatorStop(&c->anim);
			c->shadowVisible = false;
			changeState(e, s, SB_TELEPORT_WAIT);
		}
		break;
	}
}

static void sbStateTeleportWait(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		c->canDoDamage = false;
		c->localTimer = F(e)->teleportInDelay;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, SB_TELEPORT_IN);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->canDoDamage = true;
		break;
	}
}

static void sbStateTeleportIn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		Vec3 v;
		if (sbTeleportSpot(e, s, &v)) {
			c->obj.pos = v;
			sceneInvalidate(s, &c->obj);
			charRepositionOutsideWalls(c, s);
		}
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		play(e, "Phasein");
		c->shadowVisible = !e->hasShadowOff;
		break;
	}
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void sbStateVulnerable(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentHit = c->pendingHit;
		e->sbCanAlwaysBlock = false;
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		if (c->previousState == ENEMY_KNOCKDOWN_FALL) {
			play(e, "Backidle");
		} else if (!animIs(e, F(e)->hitstunAnim)) {
			play(e, "Flipover");
			// (its rank's, survival's: else its own)
			if (e->rank == 2)
				e->sbVulnerabilityTimer = F(e)->rank2VulnerableDelay > 0 ? F(e)->rank2VulnerableDelay : F(e)->vulnerableDelay;
			else if (e->rank == 3)
				e->sbVulnerabilityTimer = F(e)->rank3VulnerableDelay > 0 ? F(e)->rank3VulnerableDelay : F(e)->vulnerableDelay;
			else
				e->sbVulnerabilityTimer = F(e)->vulnerableDelay;
		}
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			play(e, "Backidle");
			c->currentHit.valid = false;
		}
		e->sbVulnerabilityTimer -= dt;
		if (e->sbVulnerabilityTimer <= 0)
			changeState(e, s, SB_VULNERABLE_GET_UP);
		break;
	case STEP_DESTRUCTOR:
		e->sbCanAlwaysBlock = true;
		c->currentHit.valid = false;
		break;
	}
}

static void sbStateVulnerableGetUp(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	if (step == STEP_CONSTRUCTOR)
		play(e, "Flipback");
	else if (step == STEP_TICK && e->c.anim.finished)
		changeState(e, s, ENEMY_IDLE);
}

// Servibot's states and its overrides of EnemySpawn's (true: handled)
static bool servibotRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
	case ENEMY_SEEKING:
		if (st == ENEMY_IDLE)
			stateIdle(e, s, step, dt);
		else
			stateSeeking(e, s, step, dt);
		if (step == STEP_TICK && !c->stateChanged && !servibotTryRangedAttack(e, s) && !c->stateChanged && sbTeleportReady(e))
			changeState(e, s, SB_TELEPORT_OUT);
		return true;
	case ENEMY_ROAMING:
		if (step == STEP_TICK && sbTeleportReady(e)) {
			changeState(e, s, SB_TELEPORT_OUT);
			return true;
		}
		return false;
	case ENEMY_HURT:
	case ENEMY_KNOCKDOWN_FALL:
		if (st == ENEMY_HURT)
			stateHurt(e, s, step, dt);
		else
			stateKnockdownFall(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			e->sbCanAlwaysBlock = false;
		else if (step == STEP_TICK)
			e->sbVulnerabilityTimer -= dt;
		else if (step == STEP_DESTRUCTOR)
			e->sbCanAlwaysBlock = true;
		return true;
	case SB_TELEPORT_OUT:      sbStateTeleportOut(e, s, step, dt); return true;
	case SB_TELEPORT_WAIT:     sbStateTeleportWait(e, s, step, dt); return true;
	case SB_TELEPORT_IN:       sbStateTeleportIn(e, s, step, dt); return true;
	case SB_VULNERABLE:        sbStateVulnerable(e, s, step, dt); return true;
	case SB_VULNERABLE_GET_UP: sbStateVulnerableGetUp(e, s, step, dt); return true;
	}
	return false;
}
