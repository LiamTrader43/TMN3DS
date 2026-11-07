// FootBow (a FootBasic): an archer that never takes a slot around a player. It stands and shoots (an arrow, or a
// lobbed one), and once it's fired its shots, waits a moment and walks off the nearer side of the screen. Included at
// the end of enemy.c.

enum { BOW_WAITING_TO_EXIT = 40 };

static bool isBow(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BOW; }

// FootBow.OnAttackEnd: its shots done, it leaves (false: EnemySpawn's)
static bool bowOnAttackEnd(Enemy* e, Scene* s)
{
	if (!isBow(e))
		return false;
	if (++e->shotsFired >= F(e)->shotsToFire) {
		changeState(e, s, BOW_WAITING_TO_EXIT);
		return true;
	}
	return false;
}

static bool bowRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE: // FootBow.StateIdle: stands; shoots whenever it may
		if (step == STEP_CONSTRUCTOR) {
			c->speed = (Vec3){ 0, 0, 0 };
			c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			play(e, getIdleAnim(c));
		} else if (step == STEP_TICK) {
			if (isReadyToAttack(e)) // (TryStartAttack)
				changeState(e, s, ENEMY_ATTACK_DEFAULT);
		}
		return true;
	case ENEMY_ROAMING: // FootBow.StateRoaming: off the nearer side of the screen, and gone
		if (step == STEP_CONSTRUCTOR) {
			c->collideWithBoundaryX = false;
			c->collisionMask &= (uint16_t)~COL_CAMERA;
			float num = pos(e).x - s->camera->x;
			float num2 = s->camera->x + (float)CAMERA_FRAME_W - pos(e).x;
			charSetFlipped(c, num < num2);
			walkInDirection(e, 1.0f * (float)charHValue(c), 0.0f * (float)charHValue(c), c->cls->walkSpeed * enemyMoveFactor(e),
			                c->cls->walkAcceleration * enemyMoveFactor(e), true);
		} else if (step == STEP_TICK) {
			if (!c->obj.visibleOnScreen)
				despawn(e, s);
		}
		return true;
	case BOW_WAITING_TO_EXIT:
		if (step == STEP_CONSTRUCTOR) {
			play(e, getIdleAnim(c));
			c->localTimer = F(e)->exitArenaDelay;
		} else if (step == STEP_TICK) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, ENEMY_ROAMING);
		}
		return true;
	}
	return false;
}
