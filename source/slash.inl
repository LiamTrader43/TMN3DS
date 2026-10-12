// Slash: the fourteenth stage's boss (a BossHenchman). His standard attack is a spinning strike across at his target
// (he hops close first); his special a tornado grab that catches the player, swings them about the arena (bouncing
// off its edges) and throws them; hit enough, he curls up in his shell and bounces at his target; his super special
// leaps off the screen to bring stalactites down on the arena, then he drops back with a boulder to throw. Included at
// the end of enemy.c (after chromedome.inl). His grab is the Rat King's (the player's side is the same).

enum { SLASH_GRAB_ANTIC = 28, SLASH_GRAB_ANTIC_REMOTE, SLASH_GRAB_ANTIC_RECOVERY, SLASH_GRAB, SLASH_GRAB_END,
       SLASH_SHELL_DEFENSE, SLASH_DEADLY_COLLAPSE, SLASH_DEADLY_COLLAPSE_LAND, SLASH_THROW_ROCK };
enum { SLASH_ACTION_SHELL_DEFENSE = 4, SLASH_ACTION_TORNADO_GRAB, SLASH_ACTION_DEADLY_COLLAPSE, SLASH_ACTION_THROW_ROCK };
#define SLASH_MAX_STALACTITES 16

typedef struct SlashState {
	const AttackStats* shellDefenseAttack, *throwableThrowAttack, *spikeFallAttack;
	float              grabRecoveryTimer;
	bool               checkGrab, hasGrabbedPlayer, grabSwingFaceUp, skipOutcome;
	int                grabSwingCount, grabSwingMaxCount, shellDefenseBounceCount;
	Player*            grabTarget;
	float              deadlyCollapseSpawnTimer;
	int                stalactitesToSpawn, stalactiteSpawnCount;
	float              stalactitePositions[SLASH_MAX_STALACTITES][2];
	int                stalactitePositionCount;
	Projectile*        throwable;
} SlashState;

static bool isSlash(const Enemy* e) { return e->boss && e->boss->slash; }
static SlashState* SL(Enemy* e) { return e->boss->slash; }
static const AttackStats* slashAttack(const Enemy* e, int index) { return attackAt(e->c.scene->attacks, index); }

static void slashInit(Enemy* e, const AttackList* attacks)
{
	SlashState* sl = calloc(1, sizeof(SlashState));
	e->boss->slash = sl;
	if (!sl)
		return;
	const LvlBoss* d = BD(e);
	sl->shellDefenseAttack = attackAt(attacks, d->slashShellDefenseAttack);
	sl->throwableThrowAttack = attackAt(attacks, d->slashBoulderThrowAttack);
	sl->spikeFallAttack = attackAt(attacks, d->slashSpikeFallAttack);
}

// Slash.Reset (after BossHenchman's)
static void slashReset(Enemy* e)
{
	SlashState* sl = SL(e);
	sl->throwable = NULL;
	sl->grabSwingFaceUp = false;
	sl->checkGrab = false;
	sl->hasGrabbedPlayer = false;
}

// Slash.GetProjectileSpawnPosition: a hair in front
static Vec3 slashSpawnPosition(const Enemy* e)
{
	Vec3 p = charProjectileSpawnPosition(&e->c);
	p.y += 0.01f;
	return p;
}

// Slash.PostTick: the boulder he carries at his hand
static void slashPostTick(Enemy* e, Scene* s)
{
	SlashState* sl = SL(e);
	if (sl->throwable) {
		sl->throwable->c.obj.pos = slashSpawnPosition(e);
		sceneInvalidate(s, &sl->throwable->c.obj);
	}
}

// Slash.ShouldIgnoreAttack: winding up his grab, only a sliding kick touches him
static bool statueIgnoresDamage(const Enemy* e, const DamageInfo* d);
bool enemySlashIgnoresDamage(const Enemy* e, const DamageInfo* d)
{
	if (isStatue(e) && statueIgnoresDamage(e, d)) // (StatueOfTyranny.ShouldIgnoreAttack)
		return true;
	extern bool superShredderIgnores(const Enemy* e, const DamageInfo* d);
	if (superShredderIgnores(e, d)) // (SuperShredder.ShouldIgnoreAttack)
		return true;
	if (!e->boss || !isSlash(e) || !d->attack)
		return false;
	return e->c.state == SLASH_GRAB_ANTIC && strcmp(d->attack->name, "PlayerSlidingKick") != 0;
}

// Slash.IsTargetInAttackRange: close enough to his target
static bool slashTargetInAttackRange(Enemy* e)
{
	float m = BD(e)->spinningStrikeHopMinimumDistance;
	return dist2(e->target->c.obj.pos.x, e->target->c.obj.pos.y, pos(e).x, pos(e).y) < m * m;
}

// Slash.GetNearestPlayerNearestAttackSlotPosition: the nearest grabbable player on screen's nearer attack slot (at
// his grab range), inside the camera's and his arena's bounds (false: none)
static bool slashNearestSlotPosition(Enemy* e, Scene* s, float* outX, float* outY)
{
	const LvlBoss* d = BD(e);
	float best = 3.4028235e38f;
	Player* pl = NULL;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		Vec3 a = pos(e), b = p->c.obj.pos;
		float d2 = (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z);
		if (p->c.obj.active && charCanCurrentlyBeGrabbed(&p->c) && !charIsDead(&p->c) && p->c.obj.visibleOnScreen && d2 < best) {
			best = d2;
			pl = p;
		}
	}
	if (!pl)
		return false;
	CombatRing* r = ring(pl);
	Vec3 g = playerGroundPosition(pl, s);
	float k = (8.0f + d->grabRange); // (AttackSlot.GetPosition(observer, reach): Player.VulnerabilityReachX 8)
	float lx = g.x + -k, ly = g.y, rx = g.x + k, ry = g.y;
	bool hasL = ringIsPositionInsideCameraBounds(r, e, lx, ly), hasR = ringIsPositionInsideCameraBounds(r, e, rx, ry);
	if (hasL || hasR) {
		int x0 = (int)fmaxf(d->attackPositionTopLeft[0], d->attackPositionBottomLeft[0]);
		int y0 = (int)fmaxf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]);
		Rect a = { x0, y0, (int)fminf(d->attackPositionTopRight[0], d->attackPositionBottomRight[0]) - x0,
		           (int)fminf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]) - y0 };
		a = rectInflate(a, -8, -8);
		if (hasL && !rectContainsPoint(a, lx, ly))
			hasL = false;
		if (hasR && !rectContainsPoint(a, rx, ry))
			hasR = false;
	}
	if (!hasL && !hasR)
		return false;
	if (!hasR || (hasL && dist2(lx, ly, pos(e).x, pos(e).y) < dist2(rx, ry, pos(e).x, pos(e).y))) {
		*outX = lx;
		*outY = ly;
	} else {
		*outX = rx;
		*outY = ry;
	}
	return true;
}

// Slash.StartAction (true: his own)
static bool slashStartAction(Enemy* e, Scene* s, uint8_t action)
{
	struct BossState* b = B(e);
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case SLASH_ACTION_SHELL_DEFENSE:
		changeState(e, s, SLASH_SHELL_DEFENSE);
		return true;
	case SLASH_ACTION_TORNADO_GRAB:
		if (e->target && (!slashTargetInAttackRange(e) || !(fabsf(pos(e).y - e->target->c.obj.pos.y) < 20.0f))) {
			float x, y;
			if (slashNearestSlotPosition(e, s, &x, &y)) {
				startHop2D(e, s, SLASH_ACTION_TORNADO_GRAB, x, y);
				return true;
			}
			b->specialCurrent = 0;
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, HENCH_ROAMING);
		} else {
			changeState(e, s, SLASH_GRAB_ANTIC);
		}
		return true;
	case SLASH_ACTION_DEADLY_COLLAPSE:
		changeState(e, s, SLASH_DEADLY_COLLAPSE);
		return true;
	case SLASH_ACTION_THROW_ROCK:
		changeState(e, s, SLASH_THROW_ROCK);
		return true;
	}
	return false; // (BossHenchman's: its slot already released)
}

// Slash.StopAction: roaming, the next is the super special every so many attacks, otherwise the special
static bool slashStopAction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	applyNormalAttackCooldown(e, s);
	if (b->currentPattern != PATTERN_ROAM)
		return false; // (BossHenchman's)
	b->standardAttackCount++;
	if (b->standardAttackCount >= d->superSpecialAttackNormalRequirement && d->superSpecialAttackNormalRequirement > 0) {
		changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
		b->standardAttackCount = 0;
	} else {
		changePattern(e, PATTERN_SPECIAL_ATTACK);
	}
	return true;
}

// Slash.TryStartStandardAttack
static void slashTryStartStandardAttack(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	startAction(e, s, ACTION_STANDARD_ATTACK);
	if (e->c.stateChanged)
		return;
	if (b->roamer.attackReady) {
		changeState(e, s, e->c.state == HENCH_ROAMING ? HENCH_STANDARD_ATTACK : HENCH_ROAMING);
	} else {
		roamerReset(&b->roamer);
		changeState(e, s, ENEMY_IDLE);
	}
}

// Slash.OnHopEnd (true: handled)
static bool slashOnHopEnd(Enemy* e, Scene* s)
{
	switch (B(e)->hopNextAction) {
	case ACTION_STANDARD_ATTACK:
		slashTryStartStandardAttack(e, s);
		return true;
	case SLASH_ACTION_DEADLY_COLLAPSE:
		changeState(e, s, SLASH_DEADLY_COLLAPSE);
		return true;
	case SLASH_ACTION_TORNADO_GRAB:
		changeState(e, s, SLASH_GRAB_ANTIC);
		return true;
	}
	return false;
}

// Slash.OnAttackOutcome: his grab catching his target (he holds them), his swing's hits (he and the player both
// freeze, the player hurt besides); once he holds someone, his grab's other hits do nothing
static bool slashReplacesAttackOutcome(Enemy* e)
{
	SlashState* sl = SL(e);
	sl->skipOutcome = sl->hasGrabbedPlayer && e->c.currentAttack == slashAttack(e, BD(e)->grabAnticAttack);
	return sl->skipOutcome;
}

static void slashOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	(void)s;
	SlashState* sl = SL(e);
	Character* c = C(e);
	if (sl->skipOutcome) {
		sl->skipOutcome = false;
		return;
	}
	if (!r->valid || !r->victim)
		return;
	const AttackStats* grab = slashAttack(e, BD(e)->grabAnticAttack);
	const AttackStats* swing = slashAttack(e, BD(e)->grabSwingAroundAttack);
	if (r->result == RESULT_HURT && c->currentAttack == grab && r->victim->kind == OBJ_PLAYER &&
	    (const Player*)r->victim == e->target && playerCanCurrentlyBeGrabbedForBigGrab((const Player*)r->victim)) {
		sl->hasGrabbedPlayer = true;
		sl->grabTarget = (Player*)r->victim;
		int a = animFind(c->anim.set, BD(e)->swingAnim);
		float dur = 0; // (GetAnimationDuration)
		if (a >= 0)
			for (uint32_t k = 0; k < c->anim.set->anims[a].frameCount; k++)
				dur += c->anim.set->frames[c->anim.set->anims[a].firstFrame + k].duration;
		sl->grabSwingMaxCount = dur > 0 ? (int)(BD(e)->grabSwingDuration / dur) : 1;
		playerStartRatKingGrab((Player*)r->victim, e, grab, sl->grabSwingMaxCount);
	}
	if ((r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN) && c->currentAttack == swing) {
		charStartFreeze(c, r->damage.freezeDuration, false);
		if (sl->grabTarget)
			charStartFreeze(&sl->grabTarget->c, r->damage.freezeDuration, false);
		if ((float)c->hp > swing->damage && sl->grabTarget)
			charHurtDirect(&sl->grabTarget->c, (int)swing->damage);
	}
}

// Slash.ThrowTarget: the player he swung about, thrown from his hand that way
static void slashThrowTarget(Enemy* e, Scene* s, float dirX, float dirY)
{
	(void)s;
	SlashState* sl = SL(e);
	Character* c = C(e);
	sl->hasGrabbedPlayer = false;
	Player* t = sl->grabTarget;
	if (!t)
		return;
	float rx = t->c.obj.pos.x, ry = t->c.obj.pos.y; // (Position2D, unless the anchor's there)
	ratKingAnchor(e, "ThrowPoint", &rx, &ry);
	Vec3 v = { rx - pos(e).x, 0, -(ry - pos(e).y) };
	const AttackStats* a = slashAttack(e, BD(e)->ratKingThrowAttack);
	DamageInfo dmg = damageInfoGenerate(a, &c->obj);
	Impulse h = a->knockdownHorizontalImpulse, v2 = a->knockdownVerticalImpulse;
	Impulse depth = { h.speed * dirY, h.deceleration * dirY };
	h.speed *= fabsf(dirX);
	h.deceleration *= fabsf(dirX);
	static const float factors[2] = { 1, 1 };
	playerStartThrown(t, c, (Vec3){ pos(e).x + v.x, pos(e).y + v.y, pos(e).z + v.z }, c->obj.flipped ? -1.0f : 1.0f, h, v2,
	                  factors, depth, &dmg);
	playerEndRatKingGrab(t, &dmg);
}

// Slash.ThrowBoulder (message 69): the boulder he carries, thrown his way
static void slashThrowBoulder(Enemy* e, Scene* s)
{
	SlashState* sl = SL(e);
	Character* c = C(e);
	if (!sl->throwable)
		return;
	sl->throwable->c.obj.pos = slashSpawnPosition(e);
	const LvlBoss* d = BD(e);
	float hv = c->obj.flipped ? -1.0f : 1.0f;
	Vec3 v = { d->slashThrowHorizontalSpeed * hv, 0, d->slashThrowVerticalSpeed };
	const AttackStats* pa = sl->throwableThrowAttack ? attackAt(s->attacks, sl->throwableThrowAttack->projectileAttack) : NULL;
	projectileThrow(sl->throwable, s, &c->obj, pa, (Vec3){ 0, 0, c->cls->gravityAcceleration }, v,
	                (Vec3){ v.x, v.y, c->cls->gravityMaxSpeed });
	sl->throwable = NULL;
}

// Slash.AnimationMessageReceived (after the rest): the throws, his grab's end
static bool slashOnAnimationEvent(Enemy* e, Scene* s, const char* event)
{
	SlashState* sl = SL(e);
	if (!strcmp(event, "ThrowPlayer")) {
		if (sl->grabTarget) // (no one else in his cone to throw at: straight ahead)
			slashThrowTarget(e, s, e->c.obj.flipped ? -1.0f : 1.0f, 0);
		return true;
	}
	if (!strcmp(event, "Throw")) {
		slashThrowBoulder(e, s);
		return true;
	}
	if (!strcmp(event, "FinishedGrab")) {
		sl->checkGrab = true;
		return true;
	}
	return false;
}

// Slash.OnSpecialGrabVictimInterrupt: his victim got away mid-grab
static void slashOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	uint8_t st = e->c.state;
	if ((st == SLASH_GRAB || st == SLASH_GRAB_ANTIC_REMOTE) && !isKO(e))
		changeState(e, s, ENEMY_IDLE);
}

// Message 67: his grab missed (back to roaming, after his recovery)
static void slashOnMissedGrab(Enemy* e, Scene* s)
{
	changePattern(e, PATTERN_ROAM);
	changeState(e, s, SLASH_GRAB_ANTIC_RECOVERY);
}

// Slash.StateRoaming: roamed out without an attack, he hops near his target (or attacks it from here)
static bool slashStateRoamingTick(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (b->roamer.attackReady || !isRoamTimedOut(e) || b->currentPattern != PATTERN_ROAM)
		return false;
	if (e->target && !slashTargetInAttackRange(e)) {
		float x, y;
		if (slashNearestSlotPosition(e, s, &x, &y)) {
			startHop2D(e, s, ACTION_STANDARD_ATTACK, x, y);
			return true;
		}
	}
	slashTryStartStandardAttack(e, s);
	return true;
}

// Slash.StateStandardAttack (after BossHenchman's): his spinning strike, across at his target so far
static void slashStateStandardAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	int before = c->attackState;
	henchStateStandardAttack(e, s, step, dt);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ c->cls->walkAcceleration, c->cls->walkAcceleration, c->cls->gravityAcceleration };
		c->hasAttackLoopTimer = false;
		c->collisionMask |= COL_CAMERA;
		break;
	case STEP_TICK: {
		const AttackStats* a = c->currentAttack;
		if (before == ATTACK_ANTIC && c->attackState == ATTACK_DELIVERY && a) {
			if (e->target) {
				float vx = e->target->c.obj.pos.x - pos(e).x, vy = e->target->c.obj.pos.y - pos(e).y;
				normalize(&vx, &vy);
				c->maxSpeed = (Vec3){ a->displacement.speed * vx, a->displacement.speed * vy, c->cls->gravityMaxSpeed };
				c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
			}
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = a->displacement.speed > 0 ? BD(e)->spinningStrikeDistance / a->displacement.speed : 1;
		}
		if (before == ATTACK_DELIVERY && c->attackState == ATTACK_RECOVERY) {
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ c->cls->walkAcceleration, c->cls->walkAcceleration, c->cls->gravityAcceleration };
		}
		if (!c->stateChanged && charHasCollidedWithPlayfieldOnX(c)) {
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = 0;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		break;
	}
}

static void slashStateGrabAntic(Enemy* e, Scene* s, int step, float dt)
{
	SlashState* sl = SL(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		c->currentAttack = slashAttack(e, BD(e)->grabAnticAttack);
		c->speed = (Vec3){ c->cls->groundHorizontalBounce.speed * (float)(-charHValue(c)), 0, c->cls->groundVerticalBounce.speed };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		sl->checkGrab = false;
		break;
	case STEP_TICK:
		if (c->anim.finished && sl->hasGrabbedPlayer)
			changeState(e, s, SLASH_GRAB);
		break;
	case STEP_POSTTICK:
		if (!sl->checkGrab)
			break;
		if (!e->target || !sl->hasGrabbedPlayer) {
			slashOnMissedGrab(e, s); // (message 67 to himself)
			return;
		}
		sl->checkGrab = false;
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void slashStateGrabAnticRecovery(Enemy* e, Scene* s, int step, float dt)
{
	SlashState* sl = SL(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Tornadograbmiss");
		sl->grabRecoveryTimer = BD(e)->grabRecoveryTime;
		break;
	case STEP_TICK:
		sl->grabRecoveryTimer -= dt;
		if (sl->grabRecoveryTimer <= 0) {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, ENEMY_IDLE);
		}
		if (e->c.anim.finished)
			play(e, "Idle");
		break;
	}
}

// Slash.StateGrab: swinging the player about the arena (turning back off its edges), so many times
static void slashStateGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	SlashState* sl = SL(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->hasArmorNoKO = true;
		c->currentAttack = slashAttack(e, d->grabSwingAroundAttack);
		c->currentAttackDamage = damageInfoGenerate(c->currentAttack, &c->obj);
		play(e, d->swingAnim);
		c->collisionMask |= COL_CAMERA;
		sl->grabSwingCount = 0;
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		charSetFlipped(c, cy < pos(e).x); // (as the game: the center's Y against his X)
		sl->grabSwingFaceUp = cy < pos(e).y;
		const AttackStats* grab = slashAttack(e, d->grabAnticAttack);
		c->speed.x = grab->displacement.speed * (float)charHValue(c);
		c->maxSpeed = (Vec3){ c->speed.x, (sl->grabSwingFaceUp ? -1.0f : 1.0f) * d->grabSwingSpeedY, c->maxSpeed.z };
		c->wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		if (charHasCollidedWithPlayfieldOnX(c) || c->col.camera.x != 0) {
			charSetFlipped(c, !c->obj.flipped);
			c->maxSpeed = (Vec3){ -c->maxSpeed.x, c->maxSpeed.y, 0 };
			c->speed = (Vec3){ c->speed.x * -d->grabSwingTurnSpeedFactor[0], c->speed.y, 0 };
		}
		if (charHasCollidedWithPlayfieldOnY(c) || c->col.camera.y != 0) {
			c->maxSpeed = (Vec3){ c->maxSpeed.x, -c->maxSpeed.y, 0 };
			c->speed = (Vec3){ c->speed.x, c->speed.y * -d->grabSwingTurnSpeedFactor[1], 0 };
			sl->grabSwingFaceUp = !sl->grabSwingFaceUp;
		}
		if (c->anim.finished) {
			if (++sl->grabSwingCount >= sl->grabSwingMaxCount) {
				c->wasStateInterrupted = false;
				changeState(e, s, SLASH_GRAB_END);
			} else {
				animatorReplay(&c->anim);
				damageInfoRefresh(&c->currentAttackDamage, false);
			}
		}
		break;
	case STEP_POSTTICK:
		if (sl->grabTarget)
			playerSetGrabReactionPosition(sl->grabTarget, pos(e));
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		c->currentAttack = NULL;
		c->currentAttackDamage.valid = false;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		sl->hasGrabbedPlayer = false;
		break;
	}
}

// Slash.StateGrabEnd: he turns to throw toward the middle of the screen, and lets go (his ThrowPlayer)
static void slashStateGrabEnd(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	SlashState* sl = SL(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charResetSpeed(c);
		float vx = s->camera->x + CAMERA_FRAME_W / 2.0f - pos(e).x; // (GetPlayerInCone: no other player)
		if ((c->obj.flipped || !(vx > 0)) && (!c->obj.flipped || !(vx < 0))) {
			charSetFlipped(c, !c->obj.flipped);
			if (sl->grabTarget)
				charSetFlipped(&sl->grabTarget->c, !sl->grabTarget->c.obj.flipped);
		}
		if (sl->grabTarget)
			playerPreEndRatKingGrab(sl->grabTarget);
		c->hasArmorNoKO = true;
		play(e, BD(e)->swingEndAnim);
		break;
	}
	case STEP_TICK:
		if (c->anim.finished) {
			changePattern(e, PATTERN_ROAM);
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->hasArmorNoKO = false;
		break;
	}
}

// Slash.StateDeadlyCollapse: up out of sight over the arena, stalactites come down on it (each at a spot clear of the
// others, its target marked), then he drops back down
static void slashStateDeadlyCollapse(Enemy* e, Scene* s, int step, float dt)
{
	SlashState* sl = SL(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	float minX = fminf(d->attackPositionTopLeft[0], d->attackPositionTopRight[0]);
	float maxX = fmaxf(d->attackPositionBottomLeft[0], d->attackPositionBottomRight[0]);
	float minY = fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]);
	float maxY = fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		charResetSpeed(c);
		charSetBodyEnabled(c, s, false);
		float x = sceneRandomFloat(s, "Slash.StateDeadlyCollapse", minX, maxX);
		float y = sceneRandomFloat(s, "Slash.StateDeadlyCollapse", minY, maxY);
		c->obj.pos = (Vec3){ x, y, 300 };
		sceneInvalidate(s, &c->obj);
		charStopAnimation(c);
		sl->deadlyCollapseSpawnTimer = 0;
		sl->stalactitesToSpawn = sceneRandomInt(s, "Slash.StateDeadlyCollapse", (int)d->stalactitesToSpawn.min,
		                                        (int)d->stalactitesToSpawn.max);
		sl->stalactiteSpawnCount = 0;
		sl->stalactitePositionCount = 0;
		break;
	}
	case STEP_TICK: {
		sl->deadlyCollapseSpawnTimer -= dt;
		if (!(sl->deadlyCollapseSpawnTimer <= 0))
			break;
		float t = d->stalactiteTimeToHitGround;
		float z = (sl->spikeFallAttack ? sl->spikeFallAttack->projAcceleration[2] : 0) * t * t * 0.5f;
		Vec3 v = { 0, 0, 0 };
		int num = 0;
		while (++num < 32) {
			v = (Vec3){ sceneRandomFloat(s, "Slash.StateDeadlyCollapse", minX, maxX),
			            sceneRandomFloat(s, "Slash.StateDeadlyCollapse", minY, maxY), z };
			bool ok = true;
			for (int k = 0; k < sl->stalactitePositionCount; k++) {
				float dx = sl->stalactitePositions[k][0] - v.x, dy = sl->stalactitePositions[k][1] - v.y;
				if (dx * dx + dy * dy < 4096.0f) { // (STALACTITE_DIST_TOO_CLOSE_SQR)
					ok = false;
					break;
				}
			}
			if (ok)
				break;
		}
		if (sl->stalactitePositionCount < SLASH_MAX_STALACTITES) {
			sl->stalactitePositions[sl->stalactitePositionCount][0] = v.x;
			sl->stalactitePositions[sl->stalactitePositionCount][1] = v.y;
			sl->stalactitePositionCount++;
		}
		Projectile* spike = sl->spikeFallAttack ? projectileSpawn(s, &c->obj, sl->spikeFallAttack, v, (Vec3){ 0, 0, 1 }) : NULL;
		if (spike)
			spike->neverOffscreenDestroyed = true; // (MinimumOffScreenTimeBeforeDestroying = float.MaxValue)
		uint16_t flags = 0;
		fxSpawn(s, "FX\\SlashSpikeTarget", (Vec3){ v.x, v.y, (float)physicsHeightAt(s->map, v.x, v.y, &flags) });
		if (++sl->stalactiteSpawnCount >= sl->stalactitesToSpawn)
			changeState(e, s, SLASH_DEADLY_COLLAPSE_LAND);
		else
			sl->deadlyCollapseSpawnTimer = d->stalactiteSpawnDelay;
		break;
	}
	case STEP_DESTRUCTOR:
		charSetBodyEnabled(c, s, true);
		break;
	}
}

// Slash.StateDeadlyCollapseLand: down with a boulder, which he throws on landing
static void slashStateDeadlyCollapseLand(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	SlashState* sl = SL(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->hasArmor = true;
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		play(e, "Deadlycollapsedrop");
		bool visible = c->anim.visible; // (SpawnThrowable: picked up, shown as he is)
		SceneObject* o = sceneSpawnPooled(s, BD(e)->slashThrowablePool, slashSpawnPosition(e));
		sl->throwable = o && o->kind == OBJ_PROJECTILE ? (Projectile*)o : NULL;
		if (sl->throwable) {
			throwablePickUp(sl->throwable, s, &c->obj);
			c->anim.visible = visible;
			sl->throwable->c.visible = visible;
		}
		c->wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		if (isOnGround(e)) {
			c->wasStateInterrupted = false;
			startAction(e, s, SLASH_ACTION_THROW_ROCK);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		stopAction(e, s);
		if (c->wasStateInterrupted && sl->throwable)
			throwableDrop(sl->throwable, s);
		break;
	}
}

static void slashStateThrowRock(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = SL(e)->throwableThrowAttack;
		changePattern(e, PATTERN_ROAM);
	}
	baseStateAttack(e, s, step, dt);
}

// Slash.StateShellDefense: curled up, he bounces at his target so many times, then strikes
static void slashStateShellDefense(Enemy* e, Scene* s, int step, float dt)
{
	SlashState* sl = SL(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = sl->shellDefenseAttack;
		sl->shellDefenseBounceCount = 0;
		c->hasAttackLoopTimer = false;
		break;
	case STEP_TICK: {
		const AttackStats* a = sl->shellDefenseAttack;
		bool endOfAnim = c->anim.finished && a && animIs(e, a->anim);
		if (endOfAnim || isOnGround(e)) {
			if (sl->shellDefenseBounceCount >= d->shellDefenseBounces) {
				slashTryStartStandardAttack(e, s);
				return;
			}
			if (endOfAnim)
				animatorPlay(&c->anim, a->animLoop, false, 1);
			float vx = 0, vy = 0;
			if (e->target) {
				vx = e->target->c.obj.pos.x - pos(e).x;
				vy = e->target->c.obj.pos.y - pos(e).y;
				normalize(&vx, &vy);
			}
			Impulse h = d->shellDefenseHorizontalBounce, v = d->shellDefenseVerticalBounce;
			c->speed = (Vec3){ h.speed * vx, h.speed * vy, v.speed };
			c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
			c->accel = (Vec3){ h.deceleration, h.deceleration, v.deceleration };
			sl->shellDefenseBounceCount++;
			damageInfoRefresh(&c->currentAttackDamage, false);
		}
		break;
	}
	}
	baseStateAttack(e, s, step, dt);
}

// Slash's states and his overrides of BossHenchman's (true: handled)
static bool slashRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case HENCH_ROAMING:
		if (step == STEP_TICK && slashStateRoamingTick(e, s))
			return true;
		henchStateRoaming(e, s, step, dt);
		return true;
	case HENCH_STANDARD_ATTACK:       slashStateStandardAttack(e, s, step, dt); return true;
	case SLASH_GRAB_ANTIC:            slashStateGrabAntic(e, s, step, dt); return true;
	case SLASH_GRAB_ANTIC_RECOVERY:   slashStateGrabAnticRecovery(e, s, step, dt); return true;
	case SLASH_GRAB:                  slashStateGrab(e, s, step, dt); return true;
	case SLASH_GRAB_END:              slashStateGrabEnd(e, s, step, dt); return true;
	case SLASH_SHELL_DEFENSE:         slashStateShellDefense(e, s, step, dt); return true;
	case SLASH_DEADLY_COLLAPSE:       slashStateDeadlyCollapse(e, s, step, dt); return true;
	case SLASH_DEADLY_COLLAPSE_LAND:  slashStateDeadlyCollapseLand(e, s, step, dt); return true;
	case SLASH_THROW_ROCK:            slashStateThrowRock(e, s, step, dt); return true;
	}
	return false;
}
