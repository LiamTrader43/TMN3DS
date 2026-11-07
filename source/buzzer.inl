// Buzzer (an EnemySpawnGroupWander) and BuzzerLaser / BuzzerDynamite: the flying robots. Without a U-turn they wander
// between spots at the screen's edges, bobbing up and down; with one (the autoscroll stages) they come in from off
// screen, swerve diagonally, loop back round and escape the way they came. Either way, a player under them gets shot
// at (BuzzerLaser: a burst of shots) or bombed. Included at the end of enemy.c.

enum { BUZZER_TURN = 40, BUZZER_UTURN_FORWARD, BUZZER_UTURN_DIAGONAL, BUZZER_UTURN_REVERSE, BUZZER_UTURN_ESCAPE };
#define BUZZER_NO_UTURN_STATE 0xFF
#define BUZZER_PI 3.14159265358979323846

static bool isBuzzer(const Enemy* e) { return e->data->e.kind == ENEMY_BUZZER_LASER || e->data->e.kind == ENEMY_BUZZER_DYNAMITE; }
static bool isBuzzerLaser(const Enemy* e) { return e->data->e.kind == ENEMY_BUZZER_LASER; }
static bool hasUTurn(const Enemy* e) { return F(e)->uturnMovementType != UTURN_NONE; }
static float horizontalValue(const Enemy* e) { return e->c.obj.flipped ? -1.0f : 1.0f; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// ParisMath.Lerp (in doubles)
static float lerpd(double from, double to, double step) { return (float)((to - from) * step + from); }

static float uturnDiagonalVerticalValue(const Enemy* e)
{
	switch (F(e)->uturnMovementType) {
	case UTURN_UPWARD:   return -1.0f;
	case UTURN_DOWNWARD: return 1.0f;
	default:             return 0.0f;
	}
}

// Buzzer.Position's setter: without the playfield (and pits not allowed), never below the ground
static void buzzerClampPosition(Enemy* e)
{
	if (e->c.obj.pos.z < 0 && !(e->c.collisionMask & COL_PLAYFIELD))
		e->c.obj.pos.z = 0; // (Scene.AllowSpawningOverPits: only on the hover-board stages)
}

static void buzzerSetPosition(Enemy* e, Scene* s, Vec3 p)
{
	e->c.obj.pos = p;
	buzzerClampPosition(e);
	sceneInvalidate(s, &e->c.obj);
}

// Buzzer.IsOnGround: flying without the playfield, it's on the ground at the bottom
static bool buzzerIsOnGroundExtra(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	return isBuzzer(e) && !(c->collisionMask & COL_PLAYFIELD) && c->obj.pos.z <= 0;
}

// Buzzer.Reset (after EnemySpawnGroupWander's), then BuzzerLaser's or BuzzerDynamite's
static void buzzerReset(Enemy* e)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	wanderReleaseToken(e); // (EnemySpawnGroupWander.Reset)
	e->wanderHasToken = false;
	e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
	e->buzzerAccumulatedTime = 0;
	e->uturnState = BUZZER_NO_UTURN_STATE;
	e->uturnReverseStartPosition = e->uturnReverseResumePosition = (Vec3){ 0, 0, 0 };
	e->uturnReverseDirection = 0;
	e->uturnStateTimer = 0;
	c->accel = (Vec3){ 0, 0, 0 };
	c->maxSpeed = (Vec3){ 0, 0, 0 };
	if (hasUTurn(e)) {
		charStopAnimation(c);
		c->shadowVisible = false; // ToggleShadow(false)
		c->collisionMask &= (uint16_t)~COL_PLAYFIELD;
		c->affectedByPassiveSpeed = false;
	}
	if (isBuzzerLaser(e)) {
		e->buzzerReach = (Rect){ 0, 0, (int)(f->flyHeight * 0.8f), (int)f->flyHeight };
		e->hasProjectileTimer = false;
		e->projectileCounter = 0;
	} else {
		e->buzzerReach = (Rect){ 0, 0, (int)f->attackTriggerRange, (int)f->flyHeight };
	}
}

// Buzzer.CheckBuzzerAttackInRange: a player under it is its target, and it attacks if it can
static bool checkBuzzerAttackInRange(Enemy* e, Scene* s)
{
	Rect box = offsetExt(e, e->buzzerReach);
	box.y -= (int)pos(e).z;
	Player* t = NULL;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (charIsDead(&p->c) || p->c.cvt->isInStateKO(&p->c))
			continue;
		if (hitsPlayer(e, box, e->defaultAttack, p))
			t = p;
	}
	setTarget(e, s, t);
	if (tryStartAttack(e, false)) {
		changeState(e, s, ENEMY_ATTACK_DEFAULT);
		return true;
	}
	return false;
}

// The bobbing (MaxSpeed's z follows a sine)
static void buzzerBob(Enemy* e, float dt)
{
	const LvlEnemyFields* f = F(e);
	e->buzzerAccumulatedTime += dt * f->motionSpeed * (float)(BUZZER_PI * 2.0);
	e->c.maxSpeed.z = (float)sin((double)e->buzzerAccumulatedTime) * f->motionRange;
}

static void startUTurnState(Enemy* e, Scene* s, uint8_t st)
{
	e->uturnState = st;
	changeState(e, s, st);
}

// Buzzer.StartUTurnForward: off screen on the side it faces away from, then on in
static void startUTurnForward(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	Vec3 p = pos(e);
	float off = f->uturnStartOffset + f->uturnExtraStartOffset;
	p.x = c->obj.flipped ? s->camera->x + (float)CAMERA_FRAME_W + off : s->camera->x - off;
	buzzerSetPosition(e, s, p);
	c->collideWithBoundaryX = false;
	c->collideWithBoundaryY = false;
	startUTurnState(e, s, BUZZER_UTURN_FORWARD);
}

// A U-turn in the idle, pending and roaming states: back to it (or starting it)
static bool continueUTurn(Enemy* e, Scene* s)
{
	if (!hasUTurn(e))
		return false;
	if (e->uturnState != BUZZER_NO_UTURN_STATE)
		changeState(e, s, e->uturnState);
	else
		startUTurnForward(e, s);
	return true;
}

static void buzzerStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		play(e, c->cls->idleAnim);
	} else if (step == STEP_TICK) {
		if (continueUTurn(e, s))
			return;
		buzzerBob(e, dt);
		if (e->selectNewWanderSpot || !e->wanderHasToken) {
			bool right = e->wanderHasToken ? e->wanderSide != WANDER_RIGHT : !c->obj.flipped;
			int side = right ? WANDER_RIGHT : WANDER_LEFT;
			int height = wanderGetToken(s, side, -1);
			e->wanderHasToken = height >= 0;
			e->wanderSide = side;
			e->wanderHeight = height;
			if (e->wanderHasToken) {
				e->selectNewWanderSpot = false;
				changeState(e, s, ENEMY_ROAMING);
			}
		} else {
			changeState(e, s, ENEMY_ROAMING);
		}
	}
}

static void buzzerStatePending(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	statePending(e, s, step, dt);
	if (!hasUTurn(e))
		return;
	switch (step) {
	case STEP_CONSTRUCTOR:
		charStopAnimation(c);
		c->shadowVisible = false;
		break;
	case STEP_TICK:
		continueUTurn(e, s);
		break;
	case STEP_DESTRUCTOR:
		animatorResume(&c->anim);
		c->shadowVisible = true; // (HasShadow)
		break;
	}
}

static void buzzerStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		wanderStart(e, s);
		if (hasUTurn(e)) {
			charStopAnimation(c);
			c->shadowVisible = false;
		}
		break;
	case STEP_TICK: {
		if (continueUTurn(e, s))
			break;
		if (!e->wanderHasToken) {
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		if (!(c->collisionMask & COL_CAMERA) && isFullyOnScreen(e, s))
			c->collisionMask |= COL_CAMERA;
		float dx = e->wanderDest[0] - pos(e).x, dy = e->wanderDest[1] - pos(e).y;
		normalize(&dx, &dy);
		walkInDirection(e, dx, dy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
		buzzerBob(e, dt);
		if (!checkBuzzerAttackInRange(e, s) && e->uturnStateTimer >= F(e)->uturnForwardDuration)
			startUTurnState(e, s, BUZZER_UTURN_DIAGONAL);
		break;
	}
	case STEP_POSTTICK:
		if (e->wanderHasToken && wanderHasReachedDestination(e))
			changeState(e, s, BUZZER_TURN);
		else if (charHasCollidedWithPlayfieldOnX(c) ||
		         (c->col.camera.x != 0 && (c->col.camera.x > 0 ? 1.0f : -1.0f) != horizontalValue(e)))
			changeState(e, s, BUZZER_TURN);
		break;
	case STEP_DESTRUCTOR:
		if (hasUTurn(e)) {
			animatorResume(&c->anim);
			c->shadowVisible = true;
		}
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		break;
	}
}

static void buzzerStateTurn(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		play(e, "Turn");
		wanderReleaseToken(e); // (its token stays its own until it gets another)
		e->selectNewWanderSpot = true;
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		buzzerBob(e, dt);
		if (c->anim.finished) {
			c->wasStateInterrupted = false;
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		if (!c->wasStateInterrupted)
			c->obj.flipped = !c->obj.flipped;
		break;
	}
}

// The forward and the diagonal: on in a straight line, for a while
static void buzzerStateUTurnLine(Enemy* e, Scene* s, int step, float dt, float dx, float dy, float speed, float accel,
                                 float duration, uint8_t next)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		e->uturnStateTimer = 0;
		walkInDirection(e, dx, dy, speed, accel, true);
		c->accel.z = 0;
		c->maxSpeed.z = 0;
		break;
	case STEP_TICK:
		e->uturnStateTimer += dt;
		if (!checkBuzzerAttackInRange(e, s) && e->uturnStateTimer >= duration)
			startUTurnState(e, s, next);
		break;
	}
}

// The "Turn" animation over: facing the other way, flying on
static void finishTurnAnimation(Enemy* e)
{
	Character* c = C(e);
	if (c->anim.finished && animIs(e, "Turn")) {
		c->obj.flipped = !c->obj.flipped;
		charSetAnimationSpeed(c, 1);
		play(e, getIdleAnim(c));
	}
}

static void buzzerStateUTurnReverse(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		e->uturnStateTimer = 0;
		e->uturnReverseStartPosition = pos(e);
		e->uturnReverseResumePosition = pos(e);
		e->uturnReverseDirection = horizontalValue(e);
		c->localTimer = 0;
		c->displacementEnabled = false;
		break;
	case STEP_TICK: {
		float before = e->uturnStateTimer;
		e->uturnStateTimer += dt;
		c->localTimer += dt;
		float duration = fmaxf(f->uturnReverseDuration, 0.01f);
		float resume = clampf(c->localTimer / 0.3f, 0, 1);
		float progress = clampf(e->uturnStateTimer / duration, 0, 1);
		float n2 = (float)sin((double)progress);
		float n3 = progress * progress * progress;
		Vec3 a = e->uturnReverseResumePosition, st = e->uturnReverseStartPosition;
		Vec3 to = { st.x + n2 * f->uturnReverseDisplacementX * e->uturnReverseDirection,
		            st.y + n3 * f->uturnReverseDisplacementY * (0.0f - uturnDiagonalVerticalValue(e)), st.z };
		buzzerSetPosition(e, s, (Vec3){ lerpd(a.x, to.x, resume), lerpd(a.y, to.y, resume), lerpd(a.z, to.z, resume) });
		finishTurnAnimation(e);
		if (checkBuzzerAttackInRange(e, s))
			break;
		if (e->uturnStateTimer >= f->uturnReverseDuration) {
			startUTurnState(e, s, BUZZER_UTURN_ESCAPE);
			break;
		}
		if (before < f->uturnReverseDuration * 0.65f && e->uturnStateTimer >= f->uturnReverseDuration * 0.65f) {
			play(e, "Turn");
			charSetAnimationSpeed(c, 0.3f);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charSetAnimationSpeed(c, 1);
		c->displacementEnabled = true;
		break;
	}
}

static void buzzerStateUTurnEscape(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		e->uturnStateTimer = 0;
		if (animIs(e, "Turn"))
			charSetAnimationSpeed(c, 0.3f);
		float dx = 0.0f - e->uturnReverseDirection, dy = 0.05f * uturnDiagonalVerticalValue(e);
		normalize(&dx, &dy);
		walkInDirection(e, dx, dy, f->uturnEscapeSpeed, f->uturnEscapeAcceleration, true);
		c->accel.z = 0;
		Vec3 sp = c->speed;
		float len = (float)sqrt((double)(sp.x * sp.x + sp.y * sp.y + sp.z * sp.z));
		c->speed = (Vec3){ len * dx, len * dy, sp.z };
		c->maxSpeed.z = 0;
		break;
	}
	case STEP_TICK:
		finishTurnAnimation(e);
		if (!checkBuzzerAttackInRange(e, s) && !c->obj.visibleOnScreen)
			enemyDespawn(e, s);
		break;
	case STEP_DESTRUCTOR:
		charSetAnimationSpeed(c, 1);
		break;
	}
}

// Buzzer's states over EnemySpawn's (false: EnemySpawn's own)
static bool buzzerRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	const LvlEnemyFields* f = F(e);
	switch (st) {
	case ENEMY_IDLE:    buzzerStateIdle(e, s, step, dt); return true;
	case ENEMY_PENDING: buzzerStatePending(e, s, step, dt); return true;
	case ENEMY_ROAMING: buzzerStateRoaming(e, s, step, dt); return true;
	case ENEMY_ATTACK_DEFAULT:
		stateAttackDefault(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			e->c.maxSpeed = (Vec3){ 0, 0, 0 };
			e->projectileCounter = 0; // (BuzzerLaser's)
		} else if (step == STEP_DESTRUCTOR) {
			e->hasProjectileTimer = false;
		}
		return true;
	case BUZZER_TURN: buzzerStateTurn(e, s, step, dt); return true;
	case BUZZER_UTURN_FORWARD:
		buzzerStateUTurnLine(e, s, step, dt, horizontalValue(e), 0, f->uturnForwardSpeed, f->uturnForwardAcceleration,
		                     f->uturnForwardDuration, BUZZER_UTURN_DIAGONAL);
		return true;
	case BUZZER_UTURN_DIAGONAL: {
		float dx = horizontalValue(e), dy = uturnDiagonalVerticalValue(e);
		normalize(&dx, &dy);
		buzzerStateUTurnLine(e, s, step, dt, dx, dy, f->uturnDiagonalSpeed, f->uturnDiagonalAcceleration,
		                     f->uturnDiagonalDuration, BUZZER_UTURN_REVERSE);
		return true;
	}
	case BUZZER_UTURN_REVERSE: buzzerStateUTurnReverse(e, s, step, dt); return true;
	case BUZZER_UTURN_ESCAPE:  buzzerStateUTurnEscape(e, s, step, dt); return true;
	}
	return false;
}

// Buzzer.OnAttackEnd / OnHurtEnd: back to its U-turn (false: EnemySpawn's)
static bool buzzerResumeUTurn(Enemy* e, Scene* s)
{
	if (!isBuzzer(e) || e->uturnState == BUZZER_NO_UTURN_STATE)
		return false;
	changeState(e, s, e->uturnState);
	return true;
}

// ShootProjectileAttack: BuzzerLaser starts its burst; BuzzerDynamite drops its dynamite straight down
static bool buzzerShoot(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const AttackStats* cur = c->currentAttack;
	if (!cur || cur->projectileAttack < 0) // (Character's "Shoot": only an attack with a projectile)
		return true;
	if (isBuzzerLaser(e)) {
		e->hasProjectileTimer = true;
		e->projectileTimer = 0;
		return true;
	}
	if (cur && cur->projectileAttack >= 0)
		projectileSpawn(s, &c->obj, attackAt(s->attacks, cur->projectileAttack), charProjectileSpawnPosition(c), (Vec3){ 0, 0, -1 });
	return true;
}

// BuzzerLaser.Tick: the burst, a shot every ProjectileDelay
static void buzzerLaserTick(Enemy* e, Scene* s, float dt)
{
	if (!e->hasProjectileTimer)
		return;
	e->projectileTimer -= dt;
	if (e->projectileTimer > 0)
		return;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	const AttackStats* pa = attackAt(s->attacks, e->defaultAttack->projectileAttack);
	projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), (Vec3){ horizontalValue(e), 0, -1 });
	scenePlaySound(s, f->shootSound);
	if (++e->projectileCounter >= f->projectileCount)
		e->hasProjectileTimer = false;
	else
		e->projectileTimer += f->projectileDelay;
}
