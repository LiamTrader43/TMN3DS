// Shredder (a BossHenchman, the fifteenth stage's last boss). His standard attack is a slash that chains into two
// more when it lands; roaming too long, he stands in a counter stance (hit by a player then, he strikes back with a
// slash or his thunder); his grudges are counters, then his legendary savate (a leap at his target that rebounds
// off a player it hits); his super special vanishes him into shadow clones (pooled Shredders, a few hits each) at
// the arena's spots. Included at the end of enemy.c (after krang.inl).

enum { SHRED_SUMMON_SHADOW_CLONES = 28, SHRED_COUNTER, SHRED_SAVATE, SHRED_SAVATE_REBOUND, SHRED_SAVATE_LANDING,
       SHRED_THUNDER, SHRED_SLASH2, SHRED_SLASH3, SHRED_APPEAR, SHRED_CLONE_KO };
enum { SHRED_ACTION_SUMMON_SHADOW_CLONES = 4, SHRED_ACTION_COUNTER, SHRED_ACTION_SAVATE, SHRED_ACTION_THUNDER };
#define SHREDDER_MAX_CLONES 4

typedef struct ShredderState {
	const AttackStats* slash2Attack, *slash3Attack, *savateAttack, *savateReboundAttack, *thunderAttack;
	Enemy*             clones[SHREDDER_MAX_CLONES];
	int                cloneCount;
	float              counterDelayTimer;
	int                damageSinceCloned;
	float              cloneAuraFXTimer, cloneAuraFXAngle; // (its aura: drawing; its timing draws numbers)
	int                cloneAuraFXRepeatCounter;
	float              cloneAuraFXCooldownTimer;
	bool               counterActivated;
	Player*            savateReboundedFrom;
	int                grudgeCount, grudgeCounterCount;
	bool               slashHitTarget;
} ShredderState;

static bool isShredder(const Enemy* e) { return e->boss && e->boss->shredder; }
static ShredderState* SH(Enemy* e) { return e->boss->shredder; }
// IsCloneVersion (PoolObject)
static bool isShredderClone(const Enemy* e) { return isShredder(e) && e->boss->d->shIsClone; }

static void shredderInit(Enemy* e, const AttackList* attacks)
{
	ShredderState* sh = calloc(1, sizeof(ShredderState));
	e->boss->shredder = sh;
	if (!sh)
		return;
	const LvlBoss* d = BD(e);
	sh->slash2Attack = attackAt(attacks, d->shSlash2Attack);
	sh->slash3Attack = attackAt(attacks, d->shSlash3Attack);
	sh->savateAttack = attackAt(attacks, d->shSavateAttack);
	sh->savateReboundAttack = attackAt(attacks, d->shSavateReboundAttack);
	sh->thunderAttack = attackAt(attacks, d->shThunderAttack);
}

// Shredder.Reset (after BossHenchman's): a clone appears, with its own few hits
static void shredderReset(Enemy* e, Scene* s)
{
	ShredderState* sh = SH(e);
	const LvlBoss* d = BD(e);
	sh->cloneCount = 0;
	sh->damageSinceCloned = 0;
	sh->cloneAuraFXTimer = 0;
	sh->cloneAuraFXAngle = 0;
	sh->cloneAuraFXRepeatCounter = 0;
	sh->cloneAuraFXCooldownTimer = sceneRandomFloat(s, "Shredder.Reset", d->shCloneAuraFXInitialCooldown.min, d->shCloneAuraFXInitialCooldown.max);
	sh->counterActivated = false;
	sh->savateReboundedFrom = NULL;
	sh->grudgeCount = 0;
	sh->grudgeCounterCount = 0;
	if (isShredderClone(e)) {
		Character* c = C(e);
		c->maxHP = d->shCloneHP + (s->playerCount - 1) * d->shCloneHPGainPerAdditionalPlayer;
		c->hp = c->maxHP;
		charSetState(c, s, SHRED_APPEAR);
	}
}

// Shredder.Tick (after the rest): his clones that are gone off his list; a clone's aura, now and again
static void shredderTick(Enemy* e, Scene* s, float dt)
{
	ShredderState* sh = SH(e);
	const LvlBoss* d = BD(e);
	for (int i = sh->cloneCount - 1; i >= 0; i--) {
		Enemy* k = sh->clones[i];
		if (!k->c.obj.active || charIsDead(&k->c)) {
			memmove(&sh->clones[i], &sh->clones[i + 1], (size_t)(sh->cloneCount - 1 - i) * sizeof(Enemy*));
			sh->cloneCount--;
		}
	}
	if (!isShredderClone(e))
		return;
	if (sh->cloneAuraFXCooldownTimer >= 0) {
		sh->cloneAuraFXCooldownTimer -= dt;
		return;
	}
	sh->cloneAuraFXTimer -= dt;
	if (sh->cloneAuraFXTimer <= 0 && sh->cloneAuraFXRepeatCounter < d->shCloneAuraFXRepeatCount) {
		sh->cloneAuraFXTimer = d->shCloneAuraFXDuration;
		int n = 30;
		float previous = sh->cloneAuraFXAngle;
		do
			sh->cloneAuraFXAngle = sceneRandomFloat(s, "Shredder.Tick", 0, 3.14159274f * 2.0f);
		while ((double)fabsf(sh->cloneAuraFXAngle - previous) < 3.141592653589793 / 8.0 && --n > 0);
		sh->cloneAuraFXRepeatCounter++;
		if (sh->cloneAuraFXRepeatCounter >= d->shCloneAuraFXRepeatCount) {
			sh->cloneAuraFXCooldownTimer = sceneRandomFloat(s, "Shredder.Tick", d->shCloneAuraFXCooldown.min, d->shCloneAuraFXCooldown.max);
			sh->cloneAuraFXRepeatCounter = 0;
		}
	}
}

// Shredder.CleanupClones: those still up beaten (Kill) or gone (Despawn)
static void shredderCleanupClones(Enemy* e, Scene* s, bool kill)
{
	ShredderState* sh = SH(e);
	for (int i = 0; i < sh->cloneCount; i++) {
		Enemy* k = sh->clones[i];
		if (!k->c.obj.active || charIsDead(&k->c) || isInStateKO(&k->c))
			continue;
		if (kill)
			changeState(k, s, SHRED_CLONE_KO); // (Enemy.Kill: its KOState)
		else
			sceneSetActive(s, &k->c.obj, false); // (GameObject2d.Despawn)
	}
	sh->cloneCount = 0;
}

// Shredder.SpawnClone: one of his pool at a spot, his own attack positions (packed with it), facing its target
static void shredderSpawnClone(Enemy* e, Scene* s, Vec3 at)
{
	ShredderState* sh = SH(e);
	SceneObject* o = sceneSpawnPooled(s, BD(e)->shClonePool, at);
	if (!o || o->kind != OBJ_ENEMY)
		return;
	Enemy* k = (Enemy*)o;
	k->creator = e;
	if (sh->cloneCount < SHREDDER_MAX_CLONES)
		sh->clones[sh->cloneCount++] = k;
	bossUpdateTarget(k, s);
	charFaceObject(C(k), k->target ? &k->target->c.obj : NULL);
}

static void shredderStartAction(Enemy* e, Scene* s, uint8_t action);

// Shredder.StartCounterAttack: struck in his counter stance, his thunder (or a slash)
static void shredderStartCounterAttack(Enemy* e, Scene* s)
{
	ShredderState* sh = SH(e);
	const LvlBoss* d = BD(e);
	float num = (float)sceneRandomDouble(s, "Shredder.StartCounterAttack");
	float num2 = fmaxf((float)(d->shCounterLightningRandomWeight + d->shCounterSlashRandomWeight), 2.0f);
	sh->counterActivated = true;
	if (num < (float)d->shCounterLightningRandomWeight / num2 || s->playerCount > d->grudgeReactionSuperSpecialMinPlayers)
		shredderStartAction(e, s, SHRED_ACTION_THUNDER);
	else
		shredderStartAction(e, s, ACTION_STANDARD_ATTACK);
}

// Shredder.Hurt: in his counter stance, a player's hit is countered (message 86, at once) instead
static bool shredderCounters(Enemy* e, Scene* s, const DamageInfo* d)
{
	if (e->c.state != SHRED_COUNTER || !d->owner || d->owner->kind != OBJ_PLAYER)
		return false;
	e->c.canChangeBetweenTicks = true;
	shredderStartCounterAttack(e, s);
	return true;
}

// Shredder.StartHopToSavate: a hop to his charge position, unless he's there already
static void shredderStartHopToSavate(Enemy* e, Scene* s)
{
	float x, y;
	chargeAttackPosition(e, true, &x, &y);
	float dx = x - pos(e).x, dy = y - pos(e).y;
	if ((float)sqrt((double)(dx * dx + dy * dy)) <= 32.0f) {
		B(e)->hopNextAction = SHRED_ACTION_SAVATE;
		onHopEnd(e, s);
	} else {
		startHop2D(e, s, SHRED_ACTION_SAVATE, x, y);
	}
}

// Shredder.StartAction
static void shredderStartAction(Enemy* e, Scene* s, uint8_t action)
{
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case SHRED_ACTION_SAVATE:
		shredderStartHopToSavate(e, s);
		break;
	case SHRED_ACTION_THUNDER:
		changeState(e, s, SHRED_THUNDER);
		break;
	case SHRED_ACTION_COUNTER:
		changeState(e, s, SHRED_COUNTER);
		break;
	case SHRED_ACTION_SUMMON_SHADOW_CLONES:
		if (isShredderClone(e) || SH(e)->cloneCount > 0)
			shredderStartAction(e, s, SHRED_ACTION_SAVATE);
		else
			changeState(e, s, SHRED_SUMMON_SHADOW_CLONES);
		break;
	default:
		bossBaseStartAction(e, s, action);
		break;
	}
}

// Shredder.StartGrudgeReaction: counters, then his savate
static void shredderStartGrudgeReaction(Enemy* e, Scene* s)
{
	ShredderState* sh = SH(e);
	onStartedGrudgeReaction(e);
	sh->grudgeCount++;
	sh->grudgeCounterCount++;
	if (sh->grudgeCounterCount <= BD(e)->shGrudgeCounterCountForSavate) {
		shredderStartAction(e, s, SHRED_ACTION_COUNTER);
		return;
	}
	sh->grudgeCounterCount = 0;
	shredderStartAction(e, s, SHRED_ACTION_SAVATE);
}

// Shredder.StartSuperSpecial: his shadow clones (if there are none), or his savate
static void shredderStartSuperSpecial(Enemy* e, Scene* s)
{
	if (isShredderClone(e) || SH(e)->cloneCount > 0 || sceneRandomDouble(s, "Shredder.StartSuperSpecial") < 0.30000001192092896)
		shredderStartAction(e, s, SHRED_ACTION_SAVATE);
	else
		shredderStartAction(e, s, SHRED_ACTION_SUMMON_SHADOW_CLONES);
}

// Shredder.OnHopEnd (BossHenchman's not called): his savate, or idle
static void shredderOnHopEnd(Enemy* e, Scene* s)
{
	if (B(e)->hopNextAction == SHRED_ACTION_SAVATE)
		changeState(e, s, SHRED_SAVATE);
	else if (!e->c.stateChanged)
		changeState(e, s, ENEMY_IDLE);
}

// Shredder.OnAttackOutcome (after the rest): a slash that lands chains on; his savate rebounds off a player
static void shredderOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	ShredderState* sh = SH(e);
	if (!attackResultDidDamage(r))
		return;
	const AttackStats* cur = e->c.currentAttack;
	if (cur == B(e)->standardAttack || cur == sh->slash2Attack || cur == sh->slash3Attack) {
		sh->slashHitTarget = true;
	} else if (e->c.state == SHRED_SAVATE && r->victim && r->victim->kind == OBJ_PLAYER) {
		sh->savateReboundedFrom = (Player*)r->victim;
		changeState(e, s, SHRED_SAVATE_REBOUND);
	}
}

// Shredder.ProcessAttackResult (after the rest): hurt enough with clones up, they all go
static void shredderAfterProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r)
{
	ShredderState* sh = SH(e);
	const LvlBoss* d = BD(e);
	if (sh->cloneCount > 0 && attackResultDidDamage(r)) {
		sh->damageSinceCloned += (int)fmaxf(r->damage.damage, 1.0f);
		if (sh->damageSinceCloned >= d->shCloneDisappearDamage + (s->playerCount - 1) * d->shCloneDisappearDamagePerAdditionalPlayer)
			shredderCleanupClones(e, s, true);
	}
}

// Shredder.OnAttackEnd (true: handled): a slash that landed chains into the next
static bool shredderOnAttackEnd(Enemy* e, Scene* s)
{
	if (!SH(e)->slashHitTarget)
		return false;
	if (e->c.state == HENCH_STANDARD_ATTACK) {
		changeState(e, s, SHRED_SLASH2);
		return true;
	}
	if (e->c.state == SHRED_SLASH2) {
		changeState(e, s, SHRED_SLASH3);
		return true;
	}
	return false;
}

// Shredder.StopAction (true: handled, BossHenchman's not called): not in his counter stance; enough grudges in the
// roam pattern, his super special next
static bool shredderStopAction(Enemy* e, Scene* s)
{
	(void)s;
	ShredderState* sh = SH(e);
	sh->counterActivated = false;
	if (e->c.state == SHRED_COUNTER)
		return true;
	if (B(e)->currentPattern == PATTERN_ROAM && !sh->counterActivated && sh->grudgeCount >= BD(e)->shGrudgeCountBeforeSpecial) {
		changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
		sh->grudgeCount = 0;
		return true;
	}
	return false;
}

// Shredder.IsNextStateAnAttackState: from a slash that landed (onto the next)
static bool shredderNextStateIsAttack(const Enemy* e)
{
	return (e->c.state == HENCH_STANDARD_ATTACK || e->c.state == SHRED_SLASH2) && e->boss->shredder->slashHitTarget;
}

static void shredderBaseStateSlashAttack(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		B(e)->roamer.attackReady = false;
		if (sh->counterActivated)
			c->hasArmor = true;
		B(e)->stateTimeElapsed = 0;
		sh->slashHitTarget = false;
		break;
	case STEP_TICK:
		B(e)->stateTimeElapsed += dt;
		break;
	case STEP_DESTRUCTOR:
		if (c->nextState != HENCH_STANDARD_ATTACK && c->nextState != SHRED_SLASH2 && c->nextState != SHRED_SLASH3)
			stopAction(e, s);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void shredderBaseStateSavateAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		c->localTimer = 0;
		break;
	case STEP_TICK:
		c->localTimer += dt;
		if (e->target && (c->maxSpeed.x != 0 || c->maxSpeed.y != 0)) {
			float dx = pos(e).x - e->target->c.obj.pos.x, dy = pos(e).y - e->target->c.obj.pos.y;
			if ((float)sqrt((double)(dx * dx + dy * dy)) < d->shSavateStopDistance && c->localTimer >= d->shSavateStopMinTravelTime) {
				float num = c->state == SHRED_SAVATE ? d->shSavateStopDecel : d->shSavateReboundStopDecel;
				c->accel = (Vec3){ num, num, c->accel.z };
				c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
			}
		}
		break;
	case STEP_POSTTICK:
		if (charHasCollidedWithPlayfieldOnZ(c)) {
			changeState(e, s, SHRED_SAVATE_LANDING);
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		if (c->nextState != SHRED_SAVATE_REBOUND)
			stopAction(e, s);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void shredderStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	henchStateRoaming(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		sh->counterDelayTimer = 0;
	} else if (step == STEP_TICK) {
		sh->counterDelayTimer += dt;
		if (!e->c.stateChanged && sh->counterDelayTimer >= BD(e)->shCounterDelayTimer)
			changeState(e, s, SHRED_COUNTER);
	}
}

static void shredderStateSlash(Enemy* e, Scene* s, int step, float dt, const AttackStats* a)
{
	if (step == STEP_CONSTRUCTOR)
		e->c.currentAttack = a;
	shredderBaseStateSlashAttack(e, s, step, dt);
}

// Vector2.NormalizedOrZero (XNA's Normalize: the length in double)
static void shNormalized(float* x, float* y)
{
	if (*x == 0 && *y == 0)
		return;
	float inv = 1.0f / (float)sqrt((double)(*x * *x + *y * *y));
	*x *= inv;
	*y *= inv;
}

static void shredderStateLegendarySavate(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (step == STEP_CONSTRUCTOR) {
		c->currentAttack = sh->savateAttack;
		sh->savateReboundedFrom = NULL;
	}
	shredderBaseStateSavateAttack(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		charSetFlipped(c, cx < pos(e).x);
		bossUpdateTarget(e, s);
		float vx = (float)charHValue(c), vy = 0;
		if (e->target) {
			vx = e->target->c.obj.pos.x - pos(e).x;
			vy = e->target->c.obj.pos.y - pos(e).y;
			shNormalized(&vx, &vy);
		}
		c->accel = (Vec3){ fabsf(vx) * d->shSavateMovementAccel, fabsf(vy) * d->shSavateMovementAccel, d->shSavateVerticalGravityAccel };
		c->speed = (Vec3){ 0, 0, d->shSavateVerticalLaunchImpulse };
		c->maxSpeed = (Vec3){ vx * d->shSavateMovementMaxSpeed, vy * d->shSavateMovementMaxSpeed, d->shSavateVerticalGravitySpeed };
	}
}

// Shredder.StateLegendarySavateRebound: off the player he hit, at another (at random) nearby, or anywhere
static void shredderStateLegendarySavateRebound(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (step == STEP_CONSTRUCTOR)
		c->currentAttack = sh->savateReboundAttack;
	shredderBaseStateSavateAttack(e, s, step, dt);
	if (step != STEP_CONSTRUCTOR)
		return;
	Player* list[SCENE_MAX_PLAYERS];
	int n = 0;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (!p || p == sh->savateReboundedFrom || !p->c.obj.active || charIsDead(&p->c))
			continue;
		float dx = p->c.obj.pos.x - pos(e).x, dy = p->c.obj.pos.y - pos(e).y;
		if ((float)sqrt((double)(dx * dx + dy * dy)) < d->shSavateReboundTargetDistance)
			list[n++] = p;
	}
	setTarget(e, s, n > 0 ? list[sceneRandomInt(s, "Shredder.StateLegendarySavateRebound", 0, n - 1)] : NULL);
	float vx, vy;
	if (e->target) {
		vx = e->target->c.obj.pos.x - pos(e).x;
		vy = e->target->c.obj.pos.y - pos(e).y;
		shNormalized(&vx, &vy);
	} else {
		float a = (float)sceneRandomDouble(s, "Shredder.StateLegendarySavateRebound") * 3.14159274f * 2.0f;
		vx = (float)cos((double)a);
		vy = (float)sin((double)a);
		if (fabsf(vx) < 1e-07f)
			vx = 0;
		if (fabsf(vy) < 1e-07f)
			vy = 0;
	}
	charSetFlipped(c, vx < 0);
	c->accel = (Vec3){ fabsf(vx) * d->shSavateReboundMovementAccel, fabsf(vy) * d->shSavateReboundMovementAccel, d->shSavateVerticalGravityAccel };
	c->speed = (Vec3){ 0, 0, d->shSavateVerticalLaunchImpulse };
	c->maxSpeed = (Vec3){ vx * d->shSavateReboundMovementMaxSpeed, vy * d->shSavateReboundMovementMaxSpeed, d->shSavateVerticalGravitySpeed };
}

// Animator.CurrentAnimationID's setter (by name)
static void shSetAnim(Enemy* e, const char* name) { animatorSetAnim(&e->c.anim, animFind(e->c.anim.set, name)); }

static void shredderStateLegendarySavateLanding(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->speed = (Vec3){ 0, 0, fminf(0, c->speed.z) };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		shSetAnim(e, BD(e)->shSavateLandingAnim);
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void shredderStateCounter(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->localTimer = 0;
		shSetAnim(e, BD(e)->shCounterAnim);
		break;
	case STEP_TICK:
		c->localTimer += dt;
		if (c->localTimer >= BD(e)->shCounterDuration)
			changeState(e, s, ENEMY_IDLE);
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		break;
	}
}

static void shredderStateThunderAttack(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->hasArmor = true;
		c->canBeHurt = false;
		c->currentAttack = sh->thunderAttack;
		sh->counterActivated = false;
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		c->canBeHurt = true;
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Shredder.StateSummonShadowClones: he vanishes, then reappears at one of the spots (at random), his clones at the
// others
static void shredderStateSummonShadowClones(Enemy* e, Scene* s, int step, float dt)
{
	ShredderState* sh = SH(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		shSetAnim(e, d->shVanishAnim);
		c->localTimer = 0;
		c->hasArmor = true;
		break;
	case STEP_TICK: {
		if (c->anim.finished)
			charStopAnimation(c);
		if (!c->anim.visible)
			c->localTimer += dt;
		if (!(c->localTimer >= d->shCloneAppearDelay))
			break;
		const float(*spots)[3] = &d->shCloneSpawn0;
		int random = sceneRandomInt(s, "Shredder.StateSummonShadowClones", 0, d->shCloneSpawnCount - 1);
		for (int i = 0; i < d->shCloneSpawnCount; i++) {
			Vec3 v = { spots[i][0], spots[i][1], spots[i][2] };
			if (i == random) {
				c->obj.pos = v; // (TeleportTo)
				sceneInvalidate(s, &c->obj);
			} else {
				shredderSpawnClone(e, s, v);
			}
		}
		sh->damageSinceCloned = 0;
		changeState(e, s, SHRED_APPEAR);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		c->hasArmor = false;
		break;
	}
}

static void shredderStateAppear(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		shSetAnim(e, BD(e)->shAppearAnim);
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			bossUpdateTarget(e, s);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
}

// Shredder.StateCloneKO: a clone's KOState; it fades, then goes back to the pool
static void shredderStateCloneKO(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charDie(c);
		shSetAnim(e, BD(e)->shCloneKOAnim);
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->speed = (Vec3){ 0, 0, fminf(c->speed.z, 0) };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		break;
	case STEP_TICK:
		if (c->anim.finished)
			sceneSetActive(s, &c->obj, false); // (Despawn)
		break;
	}
}

// Shredder.Render (a clone): copies of it about it, a little apart along its aura's angle (swelling and fading with
// its pulse), each fainter
int enemyShredderCloneAura(const Enemy* e, float offsets[][2], float* alphas, int max, uint32_t* rgba)
{
	if (!isShredderClone(e))
		return 0;
	const ShredderState* sh = e->boss->shredder;
	const LvlBoss* d = e->boss->d;
	int n = 0;
	for (int i = 0; i < d->shCloneAuraFXSplitCount && n < max; i++, n++) {
		float num = (float)d->shCloneAuraFXInitialSpacing + (float)(i * d->shCloneAuraFXSpacing);
		num *= (float)sin((double)(sh->cloneAuraFXTimer / fmaxf(d->shCloneAuraFXDuration, 0.01f) * 3.14159274f));
		float a = sh->cloneAuraFXAngle + (float)i * (3.14159274f / 180.0f * d->shCloneAuraFXAngleStep);
		offsets[n][0] = (float)cos((double)a) * num;
		offsets[n][1] = (float)sin((double)a) * num;
		alphas[n] = 1.0f - d->shCloneAuraFXAlphaStep * (float)i;
	}
	*rgba = (uint32_t)d->shCloneAuraFXColor;
	return n;
}

// Shredder's states and his overrides of BossHenchman's (true: handled)
static bool shredderRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	ShredderState* sh = SH(e);
	switch (st) {
	case HENCH_ROAMING:              shredderStateRoaming(e, s, step, dt); return true;
	case HENCH_STANDARD_ATTACK:      shredderStateSlash(e, s, step, dt, B(e)->standardAttack); return true;
	case SHRED_SLASH2:               shredderStateSlash(e, s, step, dt, sh->slash2Attack); return true;
	case SHRED_SLASH3:               shredderStateSlash(e, s, step, dt, sh->slash3Attack); return true;
	case SHRED_SUMMON_SHADOW_CLONES: shredderStateSummonShadowClones(e, s, step, dt); return true;
	case SHRED_COUNTER:              shredderStateCounter(e, s, step, dt); return true;
	case SHRED_SAVATE:               shredderStateLegendarySavate(e, s, step, dt); return true;
	case SHRED_SAVATE_REBOUND:       shredderStateLegendarySavateRebound(e, s, step, dt); return true;
	case SHRED_SAVATE_LANDING:       shredderStateLegendarySavateLanding(e, s, step, dt); return true;
	case SHRED_THUNDER:              shredderStateThunderAttack(e, s, step, dt); return true;
	case SHRED_APPEAR:               shredderStateAppear(e, s, step, dt); return true;
	case SHRED_CLONE_KO:             shredderStateCloneKO(e, s, step, dt); return true;
	}
	return false;
}
