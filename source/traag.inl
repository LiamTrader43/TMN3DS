// General Traag: the thirteenth stage's mid-boss (a BossHenchman). He hops to the wall first and tears a shield off
// it (his equipment, blocking from the front); hit enough with it up, he drops it. Without one he summons Stone
// Warriors (up to a few) and hops back for another. His special is a bazooka shot; facing away from his target, he
// waits a moment before turning. Included at the end of enemy.c (after baxter.inl).

enum { TRAAG_SHOOT = 28, TRAAG_GRAB_SHIELD_PULL, TRAAG_GRAB_SHIELD_TEAR, TRAAG_SUMMON, TRAAG_WAIT_TO_TURN };
enum { TRAAG_ACTION_SHOOT_BAZOOKA = 4, TRAAG_ACTION_GRAB_SHIELD };

typedef struct TraagState {
	const AttackStats* shootAttack;
	bool               hasShield, hasGrabbedInitialShield, jumpBackIfAlreadyShielded;
	int                shieldHitCount;
} TraagState;

static bool isTraag(const Enemy* e) { return e->boss && e->boss->traag; }
static bool traagHasShield(const Enemy* e) { return e->boss->traag->hasShield; }
static TraagState* TG(Enemy* e) { return e->boss->traag; }

static void traagInit(Enemy* e, const AttackList* attacks)
{
	TraagState* t = calloc(1, sizeof(TraagState));
	e->boss->traag = t;
	if (t)
		t->shootAttack = attackAt(attacks, BD(e)->traagShootAttack);
}

static int traagMaxStoneWarriors(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->maxStoneWarriorsEnraged : BD(e)->maxStoneWarriorsNormal;
}

// GeneralTraag.PlayEquipmentAnimation: only with his shield
static void traagSetShield(Enemy* e, bool has)
{
	TG(e)->hasShield = has;
	e->c.equipLocked = !has;
}

// GeneralTraag.Reset (after BossHenchman's): no shield; his summons wait inactive
static void traagReset(Enemy* e, Scene* s)
{
	TraagState* t = TG(e);
	traagSetShield(e, false);
	if (e->c.hasEquip)
		animatorStop(&e->c.equip);
	t->shieldHitCount = 0;
	t->hasGrabbedInitialShield = false;
	int gi = BD(e)->traagSpawnGroup;
	if (!gBossGroups || gi < 0 || gi >= gBossGroups->groupCount)
		return;
	const LvlGroup* g = &gBossGroups->groups[gi];
	for (int k = 0; k < g->memberCount; k++) {
		SceneObject* o = sceneLevelObject(s, gBossGroups->members[g->firstMember + k]);
		if (o) {
			o->startActive = false;
			sceneSetActive(s, o, false);
		}
	}
}

// GeneralTraag.DropShield: it falls from his arm, thrown off to his front
static void traagDropShield(Enemy* e, Scene* s)
{
	const LvlBoss* d = BD(e);
	Vec3 p = pos(e);
	SceneObject* o = sceneSpawnPooled(s, d->traagShieldPool, (Vec3){ p.x + 33, p.y, p.z + 31 });
	if (!o || o->kind != OBJ_PROJECTILE)
		return;
	float h = isFacingRight(e) ? 1.0f : -1.0f; // (InvertFacing)
	projectileThrow((Projectile*)o, s, &e->c.obj, NULL, (Vec3){ 0, 0, gSettings.gravityAcceleration },
	                (Vec3){ d->shieldDropInitialSpeed[0] * h, d->shieldDropInitialSpeed[1], d->shieldDropInitialSpeed[2] },
	                (Vec3){ 0, 0, gSettings.gravityMaxSpeed });
}

// GeneralTraag.ProcessAttackResult (after the rest): his shield's hits; enough, and he drops it
static void traagAfterProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r)
{
	TraagState* t = TG(e);
	if (!attackResultDidDamage(r) || !t->hasShield)
		return;
	t->shieldHitCount++;
	int loss = isEnraged(e) ? BD(e)->shieldLossHitCountEnraged : BD(e)->shieldLossHitCountNormal;
	if (t->shieldHitCount < loss)
		return;
	if (r->result == RESULT_HURT)
		play(e, "Shielddrop2");
	// (message 68: his facing as it is, no shield, the shield thrown off)
	traagSetShield(e, false);
	if (e->c.hasEquip)
		e->c.equip.visible = false;
	traagDropShield(e, s);
	B(e)->grudgeHitReceivedCount = grudgeHitCount(e);
	B(e)->grudgeTimer = 1;
}

// GeneralTraag.CanFaceTarget: with his shield, only a target on the ground
static bool traagCanFaceTarget(const Enemy* e)
{
	return e->target && (!e->boss->traag->hasShield || charIsOnGround(&e->target->c));
}

static bool traagShouldWaitToTurn(const Enemy* e)
{
	return traagCanFaceTarget(e) && fabsf(e->target->c.obj.pos.x - pos(e).x) >= 8 &&
	       (e->target->c.obj.pos.x < pos(e).x) != e->c.obj.flipped;
}

static bool traagWantsToSummon(Enemy* e)
{
	return B(e)->currentPattern == PATTERN_ROAM && !TG(e)->hasShield && B(e)->activeSummonCount < traagMaxStoneWarriors(e);
}

// GeneralTraag.StartAction (true: his own)
static bool traagStartAction(Enemy* e, Scene* s, uint8_t action)
{
	if (action != TRAAG_ACTION_SHOOT_BAZOOKA && action != TRAAG_ACTION_GRAB_SHIELD)
		return false;
	enemyReleaseCurrentSlot(e, s);
	if (action == TRAAG_ACTION_SHOOT_BAZOOKA) {
		changeState(e, s, TRAAG_SHOOT);
	} else if (TG(e)->hasShield) {
		float x, y;
		chargeAttackPosition(e, true, &x, &y);
		startHop2D(e, s, TRAAG_ACTION_SHOOT_BAZOOKA, x, y);
	} else {
		const float* g = BD(e)->grabShieldPosition;
		TG(e)->jumpBackIfAlreadyShielded = true;
		startHop3D(e, s, TRAAG_ACTION_GRAB_SHIELD, (Vec3){ g[0], g[1], g[2] });
	}
	return true;
}

// GeneralTraag.StopAction (after BossHenchman's): out of a special without a shield and with summons out, his next
// is the super special (the shield)
static void traagAfterStopAction(Enemy* e, bool wasSpecial)
{
	if (B(e)->currentPattern == PATTERN_ROAM && wasSpecial && !TG(e)->hasShield && B(e)->activeSummonCount > 0)
		changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
}

// GeneralTraag.OnHopEnd (true: handled)
static bool traagOnHopEnd(Enemy* e, Scene* s)
{
	TraagState* t = TG(e);
	switch (B(e)->hopNextAction) {
	case TRAAG_ACTION_SHOOT_BAZOOKA:
		changeState(e, s, TRAAG_SHOOT);
		return true;
	case TRAAG_ACTION_GRAB_SHIELD:
		if (t->hasShield) {
			if (t->jumpBackIfAlreadyShielded) {
				t->jumpBackIfAlreadyShielded = false;
				float cx, cy;
				attackPositionCenter(e, &cx, &cy);
				startHop2D(e, s, TRAAG_ACTION_GRAB_SHIELD, cx, cy);
			} else {
				changePattern(e, PATTERN_ROAM);
				changeState(e, s, HENCH_ROAMING);
			}
		} else {
			t->jumpBackIfAlreadyShielded = false;
			changeState(e, s, TRAAG_GRAB_SHIELD_PULL);
		}
		return true;
	}
	return false;
}

// GeneralTraag.StopHop (true: handled): without his shield, no landing dust or body changes
static bool traagStopHop(Enemy* e, Scene* s)
{
	if (TG(e)->hasShield)
		return false;
	if (!B(e)->hopFinished) {
		scenePlaySound(s, F(e)->landSound);
		B(e)->hopFinished = true;
	}
	return true;
}

static void traagStateGrabShieldPull(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
		play(e, "Grabshieldloop");
		c->canBeHurt = false;
		c->localTimer = 1;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, TRAAG_GRAB_SHIELD_TEAR);
		break;
	case STEP_DESTRUCTOR:
		c->collisionMask |= COL_PLAYFIELD;
		break;
	}
}

static void traagStateGrabShieldTear(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
		play(e, "Grabshieldpull");
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			float cx, cy;
			attackPositionCenter(e, &cx, &cy);
			startHop2D(e, s, TRAAG_ACTION_GRAB_SHIELD, cx, cy);
		}
		break;
	case STEP_DESTRUCTOR:
		if (c->hasEquip)
			c->equip.visible = true;
		traagSetShield(e, true);
		TG(e)->shieldHitCount = 0;
		c->canBeHurt = true;
		stopAction(e, s);
		c->collisionMask |= COL_PLAYFIELD;
		break;
	}
}

// GeneralTraag.StateSummon: Stone Warriors from his group (all of them, or a shuffled few up to his limit)
static void traagStateSummon(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Summon");
		c->hasArmor = true;
		break;
	case STEP_TICK: {
		if (!c->anim.finished)
			break;
		int gi = BD(e)->traagSpawnGroup, max = traagMaxStoneWarriors(e);
		if (gBossGroups && gi >= 0 && gi < gBossGroups->groupCount && b->activeSummonCount < max) {
			const LvlGroup* g = &gBossGroups->groups[gi];
			int members[32], n = 0;
			for (int i = 0; i < g->memberCount && n < 32; i++)
				if (sceneLevelObject(s, gBossGroups->members[g->firstMember + i]))
					members[n++] = gBossGroups->members[g->firstMember + i];
			if (b->activeSummonCount + n <= max) { // (SpawnInstancedGroup: a pooled copy of each, where it was placed)
				for (int i = 0; i < n; i++) {
					SceneObject* src = sceneLevelObject(s, members[i]);
					SceneObject* o = sceneSpawnPooled(s, poolFor(s, members[i]), src->initialPos);
					if (o && o->kind == OBJ_ENEMY)
						((Enemy*)o)->creator = e;
					if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
						b->activeSummons[b->activeSummonCount++] = o;
				}
			} else { // (a shuffled few: SpawnSceneInstance)
				shuffleInts(s, "Helpers.Shuffle", members, n);
				int room = max - b->activeSummonCount;
				for (int i = 0; i < room && i < n; i++) {
					SceneObject* src = sceneLevelObject(s, members[i]);
					SceneObject* o = sceneSpawnPooled(s, poolFor(s, members[i]), src->initialPos);
					if (o && o->kind == OBJ_ENEMY)
						((Enemy*)o)->creator = e;
					if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
						b->activeSummons[b->activeSummonCount++] = o;
				}
			}
		}
		b->grudgeReactionActive = false;
		startAction(e, s, ACTION_STANDARD_ATTACK);
		break;
	}
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
}

static void traagStateWaitToTurn(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, getIdleAnim(c));
		c->localTimer = F(e)->waitToTurnDuration;
		break;
	case STEP_TICK: {
		if (!e->target) {
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		bool flip = e->target->c.obj.pos.x < pos(e).x;
		c->localTimer -= dt;
		if (c->localTimer <= 0 && flip != c->obj.flipped)
			charTurnToFacePosition(c, e->target->c.obj.pos);
		else if (!c->turningAround && flip == c->obj.flipped)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	}
}

// General Traag's states and his overrides of BossHenchman's (true: handled)
static bool traagRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	TraagState* t = TG(e);
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		bossStateIdle(e, s, step, dt);
		if (step == STEP_TICK) {
			if (!t->hasGrabbedInitialShield) {
				t->hasGrabbedInitialShield = true;
				startSuperSpecial(e, s);
				return true;
			}
			if (traagWantsToSummon(e)) {
				changeState(e, s, TRAAG_SUMMON);
				return true;
			}
			if (!c->stateChanged && traagShouldWaitToTurn(e))
				changeState(e, s, TRAAG_WAIT_TO_TURN);
		}
		return true;
	case HENCH_ROAMING:
		if (step == STEP_TICK) {
			if (traagWantsToSummon(e)) {
				changeState(e, s, TRAAG_SUMMON);
				return true;
			}
			if (traagShouldWaitToTurn(e)) {
				changeState(e, s, TRAAG_WAIT_TO_TURN);
				return true;
			}
		}
		henchStateRoaming(e, s, step, dt);
		return true;
	case HENCH_HOP:
		henchStateHop(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			charResetSpeed(c);
			c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
		} else if (step == STEP_DESTRUCTOR) {
			c->collisionMask |= COL_PLAYFIELD;
		}
		return true;
	case TRAAG_SHOOT:
		if (step == STEP_CONSTRUCTOR)
			c->currentAttack = t->shootAttack;
		else if (step == STEP_DESTRUCTOR)
			stopAction(e, s);
		baseStateAttack(e, s, step, dt);
		return true;
	case TRAAG_GRAB_SHIELD_PULL: traagStateGrabShieldPull(e, s, step, dt); return true;
	case TRAAG_GRAB_SHIELD_TEAR: traagStateGrabShieldTear(e, s, step, dt); return true;
	case TRAAG_SUMMON:           traagStateSummon(e, s, step, dt); return true;
	case TRAAG_WAIT_TO_TURN:     traagStateWaitToTurn(e, s, step, dt); return true;
	}
	return false;
}
