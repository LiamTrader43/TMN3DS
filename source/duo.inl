// The fourth stage's pair of bosses, Dirtbag and Groundchuck (BossHenchmen fighting together), with BossHenchman's
// team-ups: one asks the other to join in (the rocket horn while Groundchuck charges, the dig while Dirtbag flashes)
// when the partner is about free. Included at the end of enemy.c, after boss.inl.

enum { DIRTBAG_DIG_START = 28, DIRTBAG_DIG_BURROWING, DIRTBAG_DIG_ATTACK, DIRTBAG_DIG_END, DIRTBAG_BLINDING_FLASH };
enum { GROUNDCHUCK_WAIT_FOR_ROCKET_HORN = 28, GROUNDCHUCK_ROCKET_HORN, GROUNDCHUCK_FALL_IN_HOLE, GROUNDCHUCK_CHARGE_END };
#define DUO_ACTION_SPECIAL 4  // DigNPoke, RocketHorn
#define DUO_ACTION_FLASH   5  // BlindingFlash
#define TEAM_UP_NONE       0xFF
#define PLAYFIELD_FLAG_PHYSICALS 0x0083 // (PLAYER | AI | WALL)

static bool isDirtbag(const Enemy* e) { return e->boss && e->data->e.kind == ENEMY_DIRTBAG; }
static bool isGroundchuck(const Enemy* e) { return e->boss && e->data->e.kind == ENEMY_GROUNDCHUCK; }
static bool isDuo(const Enemy* e) { return isDirtbag(e) || isGroundchuck(e); }

static float loopTimerOrZero(const Enemy* e) { return e->c.hasAttackLoopTimer ? e->c.attackLoopTimer : 0.0f; }
static float attackTimeEstimate(const Enemy* e, const AttackStats* a)
{
	return (a->anim[0] ? animDurationByName(e, a->anim) : 0.0f) + loopTimerOrZero(e) +
	       (a->animRecovery[0] ? animDurationByName(e, a->animRecovery) : 0.0f);
}

// Bebop's and Rocksteady's: an attack's start, loop and recovery animations
static float attackFullTimeEstimate(const Enemy* e, const AttackStats* a)
{
	return (a->anim[0] ? animDurationByName(e, a->anim) : 0.0f) + (a->animLoop[0] ? animDurationByName(e, a->animLoop) : 0.0f) +
	       (a->animRecovery[0] ? animDurationByName(e, a->animRecovery) : 0.0f);
}

// BossHenchman.GetCurrentActionTimeEstimate (and Dirtbag's, Groundchuck's, Bebop's, Rocksteady's): about how long until
// it's free
static float currentActionTimeEstimate(Enemy* e)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	int st = e->c.state;
	if (isDirtbag(e)) {
		float end = d->digEndAnim[0] ? animDurationByName(e, d->digEndAnim) : 0.0f;
		switch (st) {
		case DIRTBAG_DIG_START:
			return fmaxf(d->digNPokeDuration + (d->digStartAnim[0] ? animDurationByName(e, d->digStartAnim) : 0.0f) + end -
			             b->digNPokeTimer, 0);
		case DIRTBAG_DIG_BURROWING:
			return fmaxf(d->digNPokeDuration + end - b->digNPokeTimer, 0);
		case DIRTBAG_DIG_ATTACK:
			if (b->digNPokeAttackCount >= d->digNPokeRepeatCount)
				return fmaxf(attackTimeEstimate(e, b->blastAttack) + end - b->stateTimeElapsed, 0);
			return 3.4028235e38f;
		case DIRTBAG_DIG_END:
			return fmaxf(end - b->stateTimeElapsed, 0);
		case 5: // (as the game has it)
			return fmaxf(attackTimeEstimate(e, b->laserFrenzyAttack) - b->stateTimeElapsed, 0);
		}
	} else if (isBebop(e) || isRocksteady(e)) {
		// (Bebop's blast and laser frenzy, Rocksteady's blast's three shots with their hops and its grenade rain)
		bool blast = st == BEBOP_BLAST, frenzy = st == BEBOP_LASER_FRENZY;
		if (blast && isRocksteady(e))
			return fmaxf(attackFullTimeEstimate(e, b->blastAttack) + attackFullTimeEstimate(e, b->blastMidAttack) +
			             attackFullTimeEstimate(e, b->blastLastAttack) + d->hopDuration * 3.0f - b->stateTimeElapsed, 0);
		if (blast || frenzy)
			return fmaxf(attackFullTimeEstimate(e, blast ? b->blastAttack : b->laserFrenzyAttack) - b->stateTimeElapsed, 0);
	} else if (isGroundchuck(e)) {
		switch (st) {
		case GROUNDCHUCK_ROCKET_HORN:
			return fmaxf(attackTimeEstimate(e, b->blastAttack) - b->stateTimeElapsed, 0);
		case GROUNDCHUCK_FALL_IN_HOLE:
			return fmaxf(e->c.localTimer, 0);
		}
	}
	switch (st) {
	case HENCH_STANDARD_ATTACK:
		return fmaxf(attackTimeEstimate(e, b->standardAttack) - b->stateTimeElapsed, 0);
	case HENCH_TAUNT:
		return fmaxf((d->tauntAnim[0] ? animDurationByName(e, d->tauntAnim) : 0.0f) - b->stateTimeElapsed, 0);
	case HENCH_CHARGE:
		return fmaxf(3.5f + d->chargeRecoveryLoopDuration - b->stateTimeElapsed, 0);
	case HENCH_CHARGE_BOUNCE:
		return fmaxf(1.0f + d->chargeRecoveryLoopDuration - b->stateTimeElapsed, 0);
	case HENCH_CHARGE_BACKFIRE:
		return fmaxf(d->chargeBackfireStunDuration - b->stateTimeElapsed, 0);
	case HENCH_ROAMING:
	case ENEMY_IDLE:
		return 0;
	default:
		return 3.4028235e38f;
	}
}

static void duoStartAction(Enemy* e, Scene* s, uint8_t action);

// IsAvailableForTeamAssist / StartTeamAssist
static bool isAvailableForTeamAssist(const Enemy* e, uint8_t action)
{
	bool free = e->c.state == HENCH_ROAMING || e->c.state == ENEMY_IDLE;
	if (isDirtbag(e))
		return free && action == DUO_ACTION_SPECIAL;
	if (isGroundchuck(e))
		return free && action == GROUNDCHUCK_ROCKET_HORN;
	if (isBebop(e) || isRocksteady(e))
		return free;
	return false;
}

static void startTeamAssist(Enemy* e, Scene* s, uint8_t action)
{
	if (isDirtbag(e) && action == DUO_ACTION_SPECIAL)
		duoStartAction(e, s, action);
	else if (isGroundchuck(e) && action == GROUNDCHUCK_ROCKET_HORN)
		changeState(e, s, GROUNDCHUCK_WAIT_FOR_ROCKET_HORN);
	else if ((isBebop(e) || isRocksteady(e)) && (action == ACTION_BEBOP_ROCKSTEADY_CHARGE || action == ACTION_TAUNT))
		startAction(e, s, action);
}

static void resetTeamUp(struct BossState* b)
{
	b->teamUpPreparing = false;
	b->teamUpLeaderState = TEAM_UP_NONE;
	b->teamUpAssistant = NULL;
	b->teamUpAssistAction = TEAM_UP_NONE;
	b->teamUpWaitTimer = 0;
	b->teamUpLeaderFallbackState = TEAM_UP_NONE;
}

static void startTeamUpRequest(Enemy* e, uint8_t leaderState, Enemy* assistant, uint8_t assistAction, float wait,
                               uint8_t fallbackState)
{
	struct BossState* b = B(e);
	b->teamUpPreparing = true;
	b->teamUpLeaderState = leaderState;
	b->teamUpAssistant = assistant;
	b->teamUpAssistAction = assistAction;
	b->teamUpWaitTimer = wait;
	b->teamUpLeaderFallbackState = fallbackState;
}

// BossHenchman.UpdateTeamUp (in its idle and roaming): the partner joins as soon as it's free, or it goes alone
static bool updateTeamUp(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	if (!b->teamUpPreparing)
		return false;
	b->teamUpWaitTimer -= dt;
	if (b->teamUpAssistant && isAvailableForTeamAssist(b->teamUpAssistant, b->teamUpAssistAction)) {
		if (b->teamUpLeaderState != TEAM_UP_NONE)
			changeState(e, s, b->teamUpLeaderState);
		startTeamAssist(b->teamUpAssistant, s, b->teamUpAssistAction);
		b->teamUpPreparing = false;
		return true;
	}
	if (b->teamUpWaitTimer <= 0) {
		if (b->teamUpLeaderFallbackState != TEAM_UP_NONE)
			changeState(e, s, b->teamUpLeaderFallbackState);
		b->teamUpPreparing = false;
		return true;
	}
	return false;
}

// Dirtbag.Reset / Groundchuck.Reset: its partner (the scene's first of the other)
static void duoReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	resetTeamUp(b);
	b->partner = NULL;
	for (int i = 0; i < s->objectCount && !b->partner; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && o != &e->c.obj && ((isDirtbag(e) && isGroundchuck((Enemy*)o)) ||
		                                            (isGroundchuck(e) && isDirtbag((Enemy*)o))))
			b->partner = (Enemy*)o;
	}
}

// StartGrudgeReaction: Dirtbag flashes (sometimes, against a crowd), Groundchuck charges a crowd; else a standard attack
static void duoStartGrudgeReaction(Enemy* e, Scene* s)
{
	onStartedGrudgeReaction(e);
	bool multi = isGrudgeAgainstMultiplePlayers(e, s);
	if (isDirtbag(e)) {
		if (multi && sceneRandomDouble(s, "Dirtbag.StartGrudgeReaction") < (double)BD(e)->blindingFlashMultiplayerGrudgeChance)
			startAction(e, s, DUO_ACTION_FLASH);
		else
			startAction(e, s, ACTION_STANDARD_ATTACK);
	} else {
		startAction(e, s, multi ? ACTION_CHARGE : ACTION_STANDARD_ATTACK);
	}
}

// SelectSpecial: Dirtbag digs or flashes, Groundchuck fires its horn or charges
static void duoSelectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	uint8_t a, other;
	if (isDirtbag(e)) {
		if (b->grudgeReactionActive) {
			b->specialCurrent = DUO_ACTION_SPECIAL;
			return;
		}
		a = DUO_ACTION_FLASH;
		other = DUO_ACTION_SPECIAL;
	} else {
		a = DUO_ACTION_SPECIAL;
		other = ACTION_CHARGE;
	}
	double r = sceneRandomDouble(s, isDirtbag(e) ? "Dirtbag.SelectSpecial" : "Groundchuck.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	b->specialCurrent = r < (double)k ? a : other;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates)
		b->specialCurrent = b->specialCurrent == other ? a : other;
}

// StartAction (false: BossHenchman's)
static void duoStartAction(Enemy* e, Scene* s, uint8_t action)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	enemyReleaseCurrentSlot(e, s);
	if (isGroundchuck(e) && b->grudgeReactionActive && (action == DUO_ACTION_SPECIAL || action == ACTION_CHARGE)) {
		float x, y;
		chargeAttackPosition(e, true, &x, &y);
		startHop2D(e, s, action, x, y);
		b->grudgeReactionActive = false;
		return;
	}
	if (isDirtbag(e)) {
		switch (action) {
		case DUO_ACTION_SPECIAL:
			if (b->grudgeReactionActive) {
				float x, y;
				chargeAttackPosition(e, true, &x, &y);
				startHop2D(e, s, action, x, y);
				b->grudgeReactionActive = false;
			} else {
				changeState(e, s, DIRTBAG_DIG_START);
			}
			return;
		case DUO_ACTION_FLASH:
			if (b->partner && currentActionTimeEstimate(b->partner) < d->teamUpWaitForPartnerDuration)
				startTeamUpRequest(e, DIRTBAG_BLINDING_FLASH, b->partner, DUO_ACTION_SPECIAL, d->teamUpWaitForPartnerDuration,
				                   DIRTBAG_BLINDING_FLASH);
			else
				changeState(e, s, DIRTBAG_BLINDING_FLASH);
			return;
		}
	} else {
		switch (action) {
		case DUO_ACTION_SPECIAL:
			changeState(e, s, GROUNDCHUCK_ROCKET_HORN);
			return;
		case ACTION_CHARGE:
			if (b->partner && currentActionTimeEstimate(b->partner) < d->teamUpWaitForPartnerDuration)
				startTeamUpRequest(e, HENCH_CHARGE, b->partner, DUO_ACTION_SPECIAL, d->teamUpWaitForPartnerDuration, HENCH_CHARGE);
			else
				changeState(e, s, HENCH_CHARGE);
			return;
		}
	}
	bossBaseStartAction(e, s, action);
}

// Dirtbag.GetBurrowDirection: toward its target (a random way without one)
static void burrowDirection(Enemy* e, Scene* s, float* x, float* y)
{
	Vec3 p = pos(e);
	if (!e->target || (e->target->c.obj.pos.x == p.x && e->target->c.obj.pos.y == p.y)) {
		vec2FromAngle((float)(sceneRandomDouble(s, "Dirtbag.GetBurrowDirection") * 3.14159265358979323846 * 2.0), x, y);
		return;
	}
	float dx = e->target->c.obj.pos.x - p.x, dy = e->target->c.obj.pos.y - p.y;
	float k = 1.0f / (float)sqrt((double)(dx * dx + dy * dy));
	*x = dx * k;
	*y = dy * k;
}

static void duoSetSpeed(Enemy* e) { bossSetAnimationSpeed(e, enragedFactor(e)); }

static bool dirtbagRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (st) {
	case DIRTBAG_DIG_START:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->shadowVisible = false;
			play(e, d->digStartAnim);
			b->digNPokeAttackCount = 0;
			c->hasArmor = true;
			charResetSpeed(c);
			duoSetSpeed(e);
			break;
		case STEP_TICK:
			duoSetSpeed(e);
			if (c->anim.finished)
				changeState(e, s, DIRTBAG_DIG_BURROWING);
			break;
		case STEP_DESTRUCTOR:
			bossSetAnimationSpeed(e, 1);
			if (c->nextState != DIRTBAG_DIG_BURROWING) {
				stopAction(e, s);
				c->shadowVisible = true;
			}
			c->hasArmor = false;
			break;
		}
		return true;
	case DIRTBAG_DIG_BURROWING:
		switch (step) {
		case STEP_CONSTRUCTOR: {
			c->hasArmor = true;
			c->canBeHurt = false;
			bossUpdateTarget(e, s);
			play(e, d->digBurrowedAnim);
			b->digNPokeRetargetDelay = sceneRandomFloat(s, "Dirtbag.StateDigBurrowing", d->digNPokeBurrowRetargetDelay.min,
			                                            d->digNPokeBurrowRetargetDelay.max);
			b->digNPokeTimer = 0;
			burrowDirection(e, s, &b->digNPokeTargetDirection[0], &b->digNPokeTargetDirection[1]);
			c->accel = (Vec3){ 0, 0, 0 };
			c->speed = (Vec3){ b->digNPokeTargetDirection[0] * d->digNPokeBurrowMoveSpeed,
			                   b->digNPokeTargetDirection[1] * d->digNPokeBurrowMoveSpeed, 0 };
			c->maxSpeed = c->speed;
			duoSetSpeed(e);
			const char* path = b->digNPokeAttackCount == 0 ? d->digNPokeHoleTrapPath : d->digNPokeHoleTrapSmallPath;
			SceneObject* hole = sceneSpawnByPath(s, path, (Vec3){ pos(e).x + d->digNPokeHoleTrapSpawnOffset[0],
			                                                       pos(e).y + d->digNPokeHoleTrapSpawnOffset[1], pos(e).z });
			if (hole)
				sceneSetObjectFlipped(hole, c->obj.flipped);
			c->localTimer = 0;
			break;
		}
		case STEP_TICK: {
			duoSetSpeed(e);
			b->digNPokeRetargetDelay -= dt;
			if (b->digNPokeRetargetDelay < 0) {
				bossUpdateTarget(e, s);
				b->digNPokeRetargetDelay = sceneRandomFloat(s, "Dirtbag.StateDigBurrowing", d->digNPokeBurrowRetargetDelay.min,
				                                            d->digNPokeBurrowRetargetDelay.max);
				burrowDirection(e, s, &b->digNPokeTargetDirection[0], &b->digNPokeTargetDirection[1]);
			} else if (e->target) {
				burrowDirection(e, s, &b->digNPokeTargetDirection[0], &b->digNPokeTargetDirection[1]);
			}
			float vx = c->speed.x, vy = c->speed.y;
			float tx = b->digNPokeTargetDirection[0], ty = b->digNPokeTargetDirection[1];
			if ((vx != 0 || vy != 0) && (tx != 0 || ty != 0)) {
				float k = 1.0f / (float)sqrt((double)(vx * vx + vy * vy)); // (Vector2.Normalize)
				vx *= k;
				vy *= k;
				k = 1.0f / (float)sqrt((double)(tx * tx + ty * ty));
				tx *= k;
				ty *= k;
				float t = d->digNPokeBurrowTurnSpeed * dt;
				float lx = vx + (tx - vx) * t, ly = vy + (ty - vy) * t; // (Vector2.Lerp)
				c->speed = (Vec3){ lx * d->digNPokeBurrowMoveSpeed, ly * d->digNPokeBurrowMoveSpeed, 0 };
				c->maxSpeed = c->speed;
				c->localTimer -= dt;
				if (c->localTimer < 0)
					c->localTimer = 0.5f;
			}
			if (e->target) {
				float dx = pos(e).x - e->target->c.obj.pos.x, dy = pos(e).y - e->target->c.obj.pos.y;
				if ((float)sqrt((double)(dx * dx + dy * dy)) <= d->digNPokeAttackRadius) {
					changeState(e, s, DIRTBAG_DIG_ATTACK);
					break;
				}
			}
			b->digNPokeTimer += dt;
			if (b->digNPokeTimer >= d->digNPokeDuration)
				changeState(e, s, DIRTBAG_DIG_END);
			break;
		}
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			c->canBeHurt = true;
			charResetSpeed(c);
			bossSetAnimationSpeed(e, 1);
			if (c->nextState != DIRTBAG_DIG_ATTACK && c->nextState != DIRTBAG_DIG_END) {
				stopAction(e, s);
				c->shadowVisible = true;
			}
			break;
		}
		return true;
	case DIRTBAG_DIG_ATTACK:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = true;
			c->canBeHurt = false;
			c->currentAttack = b->blastAttack; // (its poke)
			bossUpdateTarget(e, s);
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
			duoSetSpeed(e);
			break;
		case STEP_TICK:
			duoSetSpeed(e);
			break;
		case STEP_DESTRUCTOR:
			bossSetAnimationSpeed(e, 1);
			if (c->nextState != DIRTBAG_DIG_BURROWING && c->nextState != DIRTBAG_DIG_END) {
				stopAction(e, s);
				c->shadowVisible = true;
			}
			c->hasArmor = false;
			c->canBeHurt = true;
			break;
		}
		baseStateAttack(e, s, step, dt);
		return true;
	case DIRTBAG_DIG_END: {
		bool fast = isEnraged(e) || isGrudgeReactionAvailable(e) || isProximityReactionAvailable(e);
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = false;
			play(e, d->digEndAnim);
			bossSetAnimationSpeed(e, fast ? d->enragedMovementSpeedFactor : 1.0f);
			b->stateTimeElapsed = 0;
			break;
		case STEP_TICK:
			bossSetAnimationSpeed(e, fast ? d->enragedMovementSpeedFactor : 1.0f);
			b->stateTimeElapsed += dt;
			if (c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			bossSetAnimationSpeed(e, 1);
			c->shadowVisible = true;
			stopAction(e, s);
			break;
		}
		return true;
	}
	case DIRTBAG_BLINDING_FLASH:
		switch (step) {
		case STEP_CONSTRUCTOR: {
			if (b->grudgeReactionActive)
				c->hasArmor = true;
			const AttackStats* a = b->laserFrenzyAttack;
			float ad = animDurationByName(e, a->animLoop);
			int dur = isEnraged(e) ? d->blindingFlashDurationEnraged : d->blindingFlashDurationNormal;
			int num = dur > 0 ? (int)ceil((double)((float)dur / ad)) : 0;
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = (float)num * ad;
			c->currentAttack = a;
			bossUpdateTarget(e, s);
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
			b->stateTimeElapsed = 0;
			duoSetSpeed(e);
			break;
		}
		case STEP_TICK: {
			duoSetSpeed(e);
			bool hit = c->currentAttackDamage.valid && c->currentAttackDamage.hasHit;
			if (c->attackState == ATTACK_STATE_DELIVERY && hit) {
				c->hasAttackLoopTimer = true;
				c->attackLoopTimer = 0;
			}
			b->stateTimeElapsed += dt;
			break;
		}
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			bossSetAnimationSpeed(e, 1);
			stopAction(e, s);
			break;
		}
		baseStateAttack(e, s, step, dt);
		return true;
	}
	return false;
}

// Groundchuck.OnChargeHitWall: it turns about (its impact animation first) and keeps charging
static void groundchuckOnChargeHitWall(Enemy* e)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (d->chargeImpactAnim[0] && c->attackState == ATTACK_STATE_DELIVERY)
		play(e, d->chargeImpactAnim);
	else
		charSetFlipped(c, !c->obj.flipped);
	c->maxSpeed = (Vec3){ c->maxSpeed.x * -1.0f, c->maxSpeed.y * 1.0f, c->maxSpeed.z * 0.0f };
	c->speed = (Vec3){ c->speed.x * (0.0f - d->bullChargeTurnSpeedFactor[0]), c->speed.y * 1.0f, c->speed.z * 0.0f };
}

static bool groundchuckRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (st) {
	case HENCH_CHARGE: // Groundchuck.StateCharge (after BossHenchman's)
		henchStateCharge(e, s, step, dt);
		switch (step) {
		case STEP_CONSTRUCTOR:
			if (e->target)
				b->chargeFaceUp = e->target->c.obj.pos.y < pos(e).y;
			b->chargeTimer = 0;
			c->wasStateInterrupted = true;
			break;
		case STEP_TICK:
			b->chargeTimer += dt;
			if (d->chargeImpactAnim[0] && animIs(e, d->chargeImpactAnim) && c->anim.finished) {
				charSetFlipped(c, !c->obj.flipped);
				animatorSetAnim(&c->anim, animFind(c->anim.set, c->currentAttack->animLoop)); // (CurrentAnimationName)
			}
			if (charHasCollidedWithPlayfieldOnY(c) && c->attackState == ATTACK_STATE_DELIVERY) {
				c->maxSpeed = (Vec3){ c->maxSpeed.x * 1.0f, c->maxSpeed.y * -1.0f, c->maxSpeed.z * 0.0f };
				c->speed = (Vec3){ c->speed.x * 1.0f, c->speed.y * (0.0f - d->bullChargeTurnSpeedFactor[1]), c->speed.z * 0.0f };
				b->chargeFaceUp = !b->chargeFaceUp;
			}
			if (c->attackState == ATTACK_STATE_DELIVERY && b->chargeTimer >= d->bullChargeDuration) {
				c->wasStateInterrupted = false;
				changeState(e, s, GROUNDCHUCK_CHARGE_END);
			}
			break;
		case STEP_DESTRUCTOR:
			if (c->wasStateInterrupted)
				stopAction(e, s);
			break;
		}
		return true;
	case GROUNDCHUCK_CHARGE_END:
		switch (step) {
		case STEP_CONSTRUCTOR:
			animatorSetAnim(&c->anim, animFind(c->anim.set, "BullChargeEnd")); // (CurrentAnimationName)
			c->maxSpeed = (Vec3){ c->maxSpeed.x * 0.0f, c->maxSpeed.y * 0.0f, c->maxSpeed.z * 1.0f };
			c->cvt->onAttackRecoveryStart(c, s);
			duoSetSpeed(e);
			break;
		case STEP_TICK:
			duoSetSpeed(e);
			if (c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			stopAction(e, s);
			bossSetAnimationSpeed(e, 1);
			break;
		}
		return true;
	case GROUNDCHUCK_WAIT_FOR_ROCKET_HORN:
		switch (step) {
		case STEP_CONSTRUCTOR:
			b->rocketHornTeamDelayTimer = 0;
			break;
		case STEP_TICK:
			b->rocketHornTeamDelayTimer -= dt;
			if (b->rocketHornTeamDelayTimer <= 0)
				changeState(e, s, GROUNDCHUCK_ROCKET_HORN);
			break;
		case STEP_DESTRUCTOR:
			b->rocketHornTeamDelayTimer = 0;
			break;
		}
		return true;
	case GROUNDCHUCK_ROCKET_HORN:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = b->blastAttack; // (its rocket horn)
			bossUpdateTarget(e, s);
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = animDurationByName(e, b->blastAttack->animLoop) * (float)d->rocketHornRepeatCount;
			duoSetSpeed(e);
			break;
		case STEP_TICK:
			duoSetSpeed(e);
			break;
		case STEP_DESTRUCTOR:
			stopAction(e, s);
			bossSetAnimationSpeed(e, 1);
			break;
		}
		baseStateAttack(e, s, step, dt);
		return true;
	case GROUNDCHUCK_FALL_IN_HOLE:
		switch (step) {
		case STEP_CONSTRUCTOR:
			duoSetSpeed(e);
			c->canBeHurt = false;
			charResetSpeed(c);
			c->localTimer = d->fallInHoleDuration;
			b->stateTimeElapsed = 0;
			play(e, d->fallInHoleAnim);
			break;
		case STEP_TICK:
			duoSetSpeed(e);
			if (c->anim.finished) {
				charStopAnimation(c);
				c->shadowVisible = false;
			}
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			c->canBeHurt = true;
			animatorResume(&c->anim);
			c->shadowVisible = true;
			bossSetAnimationSpeed(e, 1);
			break;
		}
		return true;
	}
	return false;
}

// Groundchuck.ShootProjectileAttack: the rocket horn fans out (more shots on either side)
static bool groundchuckShoot(Enemy* e, Scene* s, const AttackStats* pa)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (!isGroundchuck(e) || !b->blastAttack || pa != attackAt(s->attacks, b->blastAttack->projectileAttack))
		return false;
	const float pi = 3.14159265358979323846f;
	Vec3 p = charProjectileSpawnPosition(c);
	Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 };
	float a = vec2Angle(dir.x, dir.y);
	projectileSpawn(s, &c->obj, pa, p, dir);
	for (int i = 0; (float)i < d->rocketHornSpreadCount - 1.0f; i++) {
		float x, y;
		vec2FromAngle(a + (float)((i / 2 + 1) * (i % 2 != 0 ? 1 : -1)) * (pi / 180.0f * d->rocketHornSpreadAngle), &x, &y);
		projectileSpawn(s, &c->obj, pa, p, (Vec3){ x, y, dir.z });
	}
	return true;
}

// Groundchuck.ApplyAttack (after Character's): one of Dirtbag's holes that hurt it, and in it falls
void enemyAfterApplyAttack(Enemy* e, Scene* s, Character* attacker, const AttackResult* r)
{
	if (!isGroundchuck(e) || !attacker || attacker->obj.kind != OBJ_HAZARD || !((const Hazard*)attacker)->data->isManhole ||
	    !attackResultDidDamage(r))
		return;
	Character* c = C(e);
	Rect box = { c->box.x + (int)attacker->obj.pos.x, c->box.y + (int)attacker->obj.pos.y, c->box.w, c->box.h };
	if (!sceneRectCollidesWithPlayfield(s, box, PLAYFIELD_FLAG_PHYSICALS)) {
		c->obj.pos = attacker->obj.pos; // TeleportTo
		sceneInvalidate(s, &c->obj);
	}
	changeState(e, s, GROUNDCHUCK_FALL_IN_HOLE);
}
