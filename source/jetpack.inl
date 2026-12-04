// FootJetpack (an EnemySpawn): the flying Foot. It hovers at its flying height, circling slowly while it waits,
// swerves a little as it closes in, and its attack is a dive across the screen, shooting as it goes. No gravity
// until it's dead, then it drops. Included at the end of enemy.c.

enum { JETPACK_TURN_AROUND_AND_ATTACK = 40 };
#define JETPACK_PI 3.14159265358979323846

static bool isJetpack(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_JETPACK; }

// FootJetpack.Position's setter: kept at its flying height (between the attack's and its own while diving); in a
// knockdown, coming back down to it ends the fall. Not once dead.
static Vec3 jetpackAdjustPosition(Character* c, Vec3 p)
{
	Enemy* e = (Enemy*)c;
	if (!isJetpack(e) || isKO(e))
		return p;
	const LvlEnemyFields* f = F(e);
	if (c->currentAttack && c->currentAttack == e->defaultAttack) {
		p.z = p.z < f->attackFlyHeight ? f->attackFlyHeight : p.z > f->flyHeight ? f->flyHeight : p.z; // (Clamp)
	} else {
		if (isInStateKnockdown(c) && p.z <= f->flyHeight && c->speed.z < 0)
			e->isKnockdownFallDone = true;
		p.z = fmaxf(p.z, f->flyHeight);
	}
	return p;
}

// FootJetpack.GravityAcceleration / GravityMaxSpeed: none until it's dead (its class copy follows its HP)
static void jetpackHPChanged(Character* c)
{
	Enemy* e = (Enemy*)c;
	if (!isJetpack(e) && !(e->boss && isBaxter(e))) // (Baxter's too)
		return;
	e->cls.gravityAcceleration = isKO(e) ? gSettings.gravityAcceleration : 0.0f;
	e->cls.gravityMaxSpeed = isKO(e) ? gSettings.gravityMaxSpeed : 0.0f;
}

// Vector3Displacement.ResetSpeed
static void resetSpeed(Character* c)
{
	c->accel = c->speed = c->maxSpeed = (Vec3){ 0, 0, 0 };
	c->hasOverrideDecel = false;
}

// ParisMath.DegreeToRadian
static float degreeToRadian(float degree) { return (float)JETPACK_PI / 180.0f * degree; }

// ParisMath.Vector2FromAngle
static void vector2FromAngle(float radian, float* x, float* y)
{
	*x = (float)cos((double)radian);
	*y = (float)sin((double)radian);
	if (fabsf(*x) < 1E-07f)
		*x = 0;
	if (fabsf(*y) < 1E-07f)
		*y = 0;
}

// Vector2.Angle (ParisMath): in [0, 2π)
static float vector2Angle(float x, float y)
{
	float num = (float)atan2((double)y, (double)x);
	if (fabsf(num - (float)JETPACK_PI * 2.0f) < 1.401298E-45f)
		num = 0;
	if (num < 0)
		num = (float)JETPACK_PI * 2.0f + num;
	return num;
}

// FootJetpack.Reset (after EnemySpawn's)
static void jetpackReset(Enemy* e)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	e->shouldResetIdleOrbit = true;
	e->idleOrigin[0] = e->idleOrigin[1] = 0;
	e->idleOrbitDirection = false;
	e->idleOrbitAngle = 0;
	e->idleOrbitRadius = 0;
	e->hoverTimer = 0;
	e->isKnockdownFallDone = false;
	c->collideWithBoundaryY = false;
	c->affectedByPassiveSpeed = false;
	e->buzzerReach = (Rect){ 0, 0, (int)f->attackTriggerRange, (int)f->flyHeight };
	e->currentAttackReach = e->buzzerReach;
}

// FootJetpack.StartIdleMovement: stopped; a new orbit round where it is (unless it's still where the last began)
// (site: the draw's name for the trace test, with the state that started it after a '|', as the game's JIT
// inlines this into its callers)
static void jetpackStartIdleMovement(Enemy* e, const char* site)
{
	Character* c = C(e);
	resetSpeed(c);
	Vec3 p = pos(e);
	if (e->idleOrigin[0] != p.x || e->idleOrigin[1] != p.y || e->shouldResetIdleOrbit) {
		e->idleOrigin[0] = p.x;
		e->idleOrigin[1] = p.y;
		e->idleOrbitAngle = (float)(sceneRandomDouble(c->scene, site) * JETPACK_PI * 2.0);
		e->idleOrbitRadius = 0;
		e->idleOrbitDirection = !e->idleOrbitDirection;
		e->shouldResetIdleOrbit = false;
	}
}

// FootJetpack.TickIdleMovement: round its orbit (growing to its radius), turning back when it runs into a wall
static void jetpackTickIdleMovement(Enemy* e, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	if (c->stateChanged)
		return;
	e->idleOrbitRadius = fminf(e->idleOrbitRadius + f->idleOrbitRadiusGrowthSpeed * dt, f->idleOrbitMaxRadius);
	e->idleOrbitAngle += degreeToRadian(f->idleOrbitAngularSpeed) * (float)(!e->idleOrbitDirection ? 1 : -1) * dt;
	float ax, ay;
	vector2FromAngle(e->idleOrbitAngle, &ax, &ay);
	float vx = e->idleOrigin[0] + ax * e->idleOrbitRadius, vy = e->idleOrigin[1] + ay * e->idleOrbitRadius;
	Vec3 p = pos(e);
	Vec3 d = { vx - p.x, vy - p.y, p.z - p.z };
	c->maxSpeed = (Vec3){ 0, 0, 0 };
	if (dt > 0) {
		float k = 1.0f / dt; // (Vector3 / float)
		c->speed = (Vec3){ d.x * k, d.y * k, d.z * k };
		c->accel = (Vec3){ fabsf(d.x) * k, fabsf(d.y) * k, fabsf(d.z) * k };
	} else {
		c->speed = c->accel = (Vec3){ 0, 0, 0 };
	}
	if (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c))
		e->idleOrbitDirection = !e->idleOrbitDirection;
}

// FootJetpack.HandleSeekMovement: toward its destination, off by its swerve; flying, so no walk animation
static void jetpackHandleSeekMovement(Enemy* e, float* outX, float* outY)
{
	Character* c = C(e);
	*outX = *outY = 0;
	if (!e->hasSeekDestination || c->turningAround || !e->canMove)
		return;
	Vec3 p = pos(e);
	float vx = e->seekDestination[0] - p.x, vy = e->seekDestination[1] - p.y;
	float dx, dy;
	vector2FromAngle(((vx != 0 || vy != 0) ? vector2Angle(vx, vy) : 0.0f) + e->seekAngleOffset, &dx, &dy);
	bool turnAnim = c->cls->turnAnim[0] != 0;
	moveInDirection(e, dx, dy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), shouldFaceSeekMovement(e) && !turnAnim);
	if (shouldFaceSeekMovement(e) && turnAnim && c->maxSpeed.x != 0) {
		int n = signi(c->maxSpeed.x);
		if (n != charHValue(c)) {
			charTurnToFacePosition(c, (Vec3){ p.x + 1.0f * (float)n, p.y, p.z });
			charSetAnimationSpeed(c, 1);
		}
	}
	*outX = dx;
	*outY = dy;
}

// FootJetpack.Tick (after EnemySpawn's): the hover bobs its sprite

static void jetpackTick(Enemy* e, float dt)
{
	Character* c = C(e);
	if (!isKO(e) && !isInStateKnockdown(c)) {
		float v = (float)sin((double)(e->hoverTimer * 5.0f)) * 8.0f;
		c->animOffset = (Vec3){ 0.0f * v, 0.0f * v, 1.0f * v };
		e->hoverTimer += dt;
	}
}

// "StartAttackDrop": the dive (down, then back up, across)
static void jetpackStartAttackDrop(Enemy* e)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	float h = (float)charHValue(c);
	c->speed = (Vec3){ f->attackSpeedX * h, 0, f->attackStartSpeedZ };
	c->accel = (Vec3){ f->attackDecelerationX, 0, f->attackAccelerationZ };
	c->maxSpeed = (Vec3){ f->attackSpeedX * h, 0, f->attackMaxSpeedZ };
}

// FootJetpack.StartAttack (after Character's): its shooting loop lasts its shots
static void jetpackStartAttack(Enemy* e, const AttackStats* attack)
{
	Character* c = C(e);
	if (attack != e->defaultAttack)
		return;
	c->hasAttackLoopTimer = true;
	c->attackLoopTimer = animDurationByName(e, c->currentAttack->animLoop) * (float)F(e)->attackShotCount;
}

// FootJetpack.OnAttackRecoveryStart (after Character's): only climbing back up from there
static void jetpackOnAttackRecoveryStart(Enemy* e)
{
	Character* c = C(e);
	if (c->currentAttack == e->defaultAttack)
		c->maxSpeed = (Vec3){ c->maxSpeed.x * 0.0f, c->maxSpeed.y * 0.0f, c->maxSpeed.z * 1.0f };
}

static bool jetpackRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case JETPACK_TURN_AROUND_AND_ATTACK:
		if (step == STEP_CONSTRUCTOR)
			charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		else if (step == STEP_TICK && !c->turningAround)
			selectDefaultAttackState(e, s);
		return true;
	case ENEMY_SEEKING:
		stateSeeking(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			const LvlEnemyFields* f = F(e);
			float num = degreeToRadian(sceneRandomFloat(s, "FootJetpack.StateSeeking", f->seekMovementAngleSpread.min,
			                                            f->seekMovementAngleSpread.max));
			int num2 = !(sceneRandomDouble(s, "FootJetpack.StateSeeking") < 0.5) ? 1 : -1;
			e->seekAngleOffset = num * (float)num2;
			resetSpeed(c);
			if (!c->turningAround)
				play(e, getIdleAnim(c));
			c->collisionMask |= COL_CAMERA;
		} else if (step == STEP_DESTRUCTOR) {
			resetSpeed(c);
			e->shouldResetIdleOrbit = true;
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		}
		return true;
	case ENEMY_ATTACK_DEFAULT:
		if (step == STEP_CONSTRUCTOR) {
			c->collisionMask |= COL_CAMERA;
		} else if (step == STEP_TICK) {
			if (c->col.camera.x != 0) {
				onAttackEnd(e, s);
				return true;
			}
		} else if (step == STEP_DESTRUCTOR) {
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		}
		stateAttackDefault(e, s, step, dt);
		return true;
	case ENEMY_KNOCKDOWN_FALL:
		stateKnockdownFall(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			e->isKnockdownFallDone = false;
			if (charIsDead(c))
				play(e, F(e)->koAnim);
		} else if (step == STEP_TICK) {
			if (e->isKnockdownFallDone)
				onHurtEnd(e, s);
		} else if (step == STEP_DESTRUCTOR) {
			e->shouldResetIdleOrbit = true;
		}
		return true;
	case ENEMY_FALL:
		stateFall(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			c->accel.z = gSettings.gravityAcceleration;
			c->maxSpeed.z = gSettings.gravityMaxSpeed;
		}
		return true;
	case ENEMY_KO:
		if (step != STEP_TICK)
			stateKO(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			c->accel.z = gSettings.gravityAcceleration;
			c->maxSpeed.z = gSettings.gravityMaxSpeed;
			// (Exploding enemies: a custom game setting only)
		} else if (step == STEP_TICK) {
			if (isOnGround(e) && !animIs(e, "Death"))
				play(e, "Death");
			else if ((c->anim.finished && animIs(e, "Death")) || (!c->obj.visibleOnScreen && pos(e).z < 0))
				despawn(e, s);
		}
		return true;
	}
	return false;
}
