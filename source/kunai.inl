// FootKunai (included by enemy.c): a Foot that jumps back throwing three kunai at once (its default attack, picked
// again by weight after each attack), and comes in jumping onto the screen with that throw.

enum { KUNAI_JUMP_ATTACK = 40, KUNAI_RUN_IN_JUMP_THROW };

static bool isKunai(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_KUNAI; }

// FootKunai.KUNAI_THROW_ANGLE
static const float kKunaiThrowAngle[3] = { 80.0f, 63.0f, 45.0f };

// FootKunai.Reset (after FootBasic's): its reach its melee's, its first attack the throw
static void kunaiReset(Enemy* e)
{
	e->currentAttackReach = charGetAttackReach(C(e), e->meleeAttack);
	e->defaultAttack = e->specialAttack;
}

// FootKunai.StopAttack (after EnemySpawn's): its next default attack, the throw or its melee by their weights
static void kunaiStopAttack(Enemy* e, Scene* s, const char* site)
{
	float num = (float)(F(e)->weightAttack + F(e)->weightThrow);
	bool flag = num > 0 && (float)sceneRandomDouble(s, site) < (float)F(e)->weightThrow / num;
	e->defaultAttack = flag ? e->specialAttack : e->meleeAttack;
}

// FootKunai.ShootProjectileAttack: three kunai, fanned down from its hand, each with its own animation
static bool kunaiShoot(Enemy* e, Scene* s, const AttackStats* pa)
{
	if (!isKunai(e) && F(e)->kind != ENEMY_FOOT_ELITE) // (FootElite.ShootProjectileAttack: the same)
		return false;
	Character* c = C(e);
	for (int i = 0; i < 3; i++) {
		float r = kKunaiThrowAngle[i] * (3.14159265f / 180.0f); // (ParisMath.DegreeToRadian)
		float x = (float)cos(r), y = (float)sin(r);                 // (Vector2FromAngle)
		x = fabsf(x) < 1e-7f ? 0 : x;
		y = fabsf(y) < 1e-7f ? 0 : y;
		Vec3 dir = { c->obj.flipped ? -x : x, 0, -y }; // (To3D, InvertFacing)
		Projectile* pr = projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
		if (pr) {
			char name[40];
			snprintf(name, sizeof(name), "%s0%d", F(e)->projectileAnimPrefix, i + 1);
			charPlayAnimation(&pr->c, name, false, 1);
		}
	}
	return true;
}

// FootKunai.SelectDefaultAttackState: the throw is jumped into, fully on screen
static bool kunaiSelectDefaultAttackState(Enemy* e, Scene* s)
{
	if (!isKunai(e) || e->defaultAttack != e->specialAttack || !isFullyOnScreen(e, s))
		return false;
	changeState(e, s, KUNAI_JUMP_ATTACK);
	return true;
}

// FootKunai.StateJumpAttack: a jump back, the throw a moment in, landing back at idle
static void kunaiStateJumpAttack(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = e->specialAttack;
		c->speed = (Vec3){ f->jumpHorizontalImpulse.speed * (float)(-charHValue(c)), 0, f->jumpVerticalSpeed };
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charJumpGravity(c) };
		play(e, "JumpUp");
		c->localTimer = f->kunaiThrowAttackDelayAfterJump;
		c->isWaitingForCollisionUpdate = true;
		c->collisionMask |= COL_CAMERA;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0 && animIs(e, "JumpUp"))
			play(e, c->currentAttack->anim);
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
			return;
		}
		if (c->anim.finished && animIs(e, c->currentAttack->anim)) {
			play(e, "JumpFall");
		} else if (charIsOnGround(c)) {
			spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// FootKunai.StateRunInJumpThrow: from just off screen it jumps in to its landing spot, throwing on the way
static void kunaiStateRunInJumpThrow(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = e->specialAttack;
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		if (e->strategy == STRAT_KITE_IN) { // (let go of its kite: it falls from there, throwing)
			c->localTimer = 0;
			c->isWaitingForCollisionUpdate = true;
			if (!(c->collisionMask & COL_CAMERA) && isFullyOnScreen(e, s))
				c->collisionMask |= COL_CAMERA;
			break;
		}
		Rect z = sceneScreenZone(s);
		c->obj.pos.x = !c->obj.flipped ? (float)z.x - 80.0f : (float)(z.x + z.w) + 80.0f;
		float num = f->runInJumpThrowDistanceInstance > 0 ? f->runInJumpThrowDistanceInstance : f->runInJumpThrowDistance;
		Vec3 to = { !c->obj.flipped ? (float)z.x + num : (float)(z.x + z.w) - num, c->obj.pos.y, c->obj.pos.z };
		play(e, "JumpUp");
		c->localTimer = f->kunaiThrowAttackDelayAfterRunInJump;
		float vx = to.x - c->obj.pos.x, vy = to.y - c->obj.pos.y, vz = to.z - c->obj.pos.z;
		float len = sqrtf(vx * vx + vy * vy);
		float nx = len > 0 ? vx / len : 0, ny = len > 0 ? vy / len : 0; // (NormalizedOrZero)
		if (fabsf(len) > 0.01f) {
			float a = (float)atan(vz / len);
			float t = (float)(fabs((double)len * cos(a)) / (double)f->jumpThrowDistanceToTimeRatio[0] +
			                  fabs((double)vz * sin(a)) / (double)f->jumpThrowDistanceToTimeRatio[1]);
			if (t > 0) {
				float sp = len / t;
				float vzs = (0.0f - (vz - charGravityAccel(c) * 0.5f * t * t)) / t;
				float lo = f->jumpThrowDistanceToTimeRatio[1] / 1.5f, hi = f->jumpThrowDistanceToTimeRatio[1] * 2.0f;
				vzs = vzs < lo ? lo : vzs > hi ? hi : vzs;
				c->speed = (Vec3){ nx * sp, ny * sp, vzs };
				c->maxSpeed = (Vec3){ nx * sp, ny * sp, charGravityMax(c) };
				c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
				FX* fx = spawnFXAt(e, s, gSettings.environmentalVFXPath, -0.1f, "DustJump");
				if (fx)
					fx->obj.flipped = c->obj.flipped;
				break;
			}
		}
		onAttackEnd(e, s);
		break;
	}
	case STEP_TICK:
		if (!(c->collisionMask & COL_CAMERA) && isFullyOnScreen(e, s))
			c->collisionMask |= COL_CAMERA;
		c->localTimer -= dt;
		if (c->localTimer <= 0 && (animIs(e, "JumpUp") || (e->strategy == STRAT_KITE_IN && animIs(e, "Kitedetach"))))
			play(e, c->currentAttack->anim);
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (c->isWaitingForCollisionUpdate) {
			c->isWaitingForCollisionUpdate = false;
		} else if (c->anim.finished && animIs(e, c->currentAttack->anim)) {
			play(e, "JumpFall");
		} else if (charIsOnGround(c)) {
			spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, isNextStateAnAttackState(e));
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			c->collisionMask |= COL_CAMERA;
		break;
	}
}

static bool kunaiRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case KUNAI_JUMP_ATTACK:       kunaiStateJumpAttack(e, s, step, dt); return true;
	case KUNAI_RUN_IN_JUMP_THROW: kunaiStateRunInJumpThrow(e, s, step, dt); return true;
	}
	return false;
}

// FootKunai.DoRunInJumpThrow (the KunaiJumpThrow spawn)
static void kunaiDoRunInJumpThrow(Enemy* e, Scene* s)
{
	charSetBodyEnabled(C(e), s, true);
	changeState(e, s, KUNAI_RUN_IN_JUMP_THROW);
}
