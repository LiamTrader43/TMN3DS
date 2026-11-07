// FootMotorcycle (an EnemySpawn): the Foot biker that waits off screen, warns, then rides across it at the player
// and back, faster each time; knocked off (its KO and knockdown KO are its slide), its rider tumbles off and the bike
// slides to a stop and explodes. FootMotorcycleRider is a FootSoldier thrown off it. Included at the end of enemy.c.

enum { MOTO_SLIDING = 40, MOTO_ATTACK_WARNING, MOTO_PRE_ATTACK };

static bool isMoto(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_MOTORCYCLE; }

bool enemyCanUseKOHitVFX(const Enemy* e) { return !isMoto(e); }

static const AnimSet* gWarningSet;
static const AnimSet* enemyWarningSet(void) { return gWarningSet; }

void enemySetWarningSet(const AnimSet* set) { gWarningSet = set; }

// WarningIcon.PlayLeft / PlayRight: the screen edge's warning, from its start, at that speed
static void warningPlay(Enemy* e, bool right, float speed)
{
	if (!e->warning.set)
		return;
	int i = animFind(e->warning.set, right ? "RightEnemies" : "LeftEnemies");
	if (i < 0)
		return;
	animatorSetAnim(&e->warning, i);
	animatorReplay(&e->warning);
	e->warning.playSpeed = speed;
}

static void motoReset(Enemy* e, Scene* s)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	e->isFirstAttack = true;
	if (e->warning.set) { // (WarningIcon.Reset: stopped)
		animatorReset(&e->warning);
		e->warning.visible = false;
		e->warning.paused = true;
	}
	e->currentExtraAttackSpeed = f->extraAttackSpeedStart < f->extraAttackSpeedMax ? f->extraAttackSpeedStart : f->extraAttackSpeedMax;
	e->currentCooldownSpeedFactor =
	    f->cooldownSpeedFactorStart < f->cooldownSpeedFactorMax ? f->cooldownSpeedFactorStart : f->cooldownSpeedFactorMax;
	e->spawnDelayedRider = 0;
	charStopAnimation(c);
	c->shadowVisible = false;
	charSetBodyEnabled(c, s, false);
	c->collideWithBoundaryX = c->collideWithBoundaryY = false;
}

// FootMotorcycle.PlayAnimation: a wheelie kicks up its dust; rolling off (moving), the ground's
static void motoOnPlayAnimation(Enemy* e, Scene* s, const char* name)
{
	Vec3 p = pos(e);
	if (!strcmp(name, "MotorcycleWheelie")) {
		FX* fx = fxSpawn(s, F(e)->wheelieDustFXPath, (Vec3){ p.x, p.y + 0.1f, p.z });
		if (fx) {
			fxPlay(fx, "Dustwheelie");
			fx->obj.flipped = e->c.obj.flipped;
		}
	} else if (!strcmp(name, "MotorcycleRoll") && e->c.maxSpeed.x != 0) {
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ p.x, p.y + 0.1f, p.z });
		if (fx) {
			fxPlay(fx, "Dustrunning");
			fx->obj.flipped = e->c.obj.flipped;
		}
	}
}

// FootMotorcycle.Tick (after EnemySpawn's): each loop of its roll, dust
static void motoTick(Enemy* e, Scene* s)
{
	Character* c = C(e);
	if (c->obj.visibleOnScreen && c->visible && animIs(e, "MotorcycleRoll") && c->anim.finished) {
		const float* o = F(e)->dustFXOffset;
		Vec3 p = pos(e);
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath,
		                 (Vec3){ p.x + (c->obj.flipped ? -o[0] : o[0]), p.y + o[1], p.z + o[2] });
		if (fx) {
			fxPlay(fx, "Dustrunning");
			fx->obj.flipped = c->obj.flipped;
		}
	}
	if (inState(e, MOTO_ATTACK_WARNING) && e->warning.set)
		; // (the warning ticks in its state)
}

// SpawnRider: the rider tumbles off backwards, joining the camera block's wave
// FootMotorcycleRider.Setup: thrown off (a Knucklehead's pilot too)
static void riderSetup(Enemy* r, Scene* s, bool flipped)
{
	Character* rc = C(r);
	const LvlEnemyFields* rf = F(r);
	r->strategy = STRAT_KNOCKDOWN_IN_PLACE;
	if (sceneAutoScroll(s)) { // (Character.Die: on an autoscroll stage it's already gone)
		rc->hp = 0;
		rc->canBeHurt = false;
		rc->canDoDamage = false;
	}
	rc->obj.flipped = flipped;
	rc->collisionMask |= COL_CAMERA;
	rc->speed = (Vec3){ rf->riderSpawnHorizontalSpeed * (float)(-charHValue(rc)), 0, rf->riderSpawnVerticalSpeed };
	rc->maxSpeed = (Vec3){ rc->speed.x, 0, charGravityMax(rc) };
	rc->accel = (Vec3){ 0, 0, charGravityAccel(rc) };
	play(r, rf->knockdownAscendingAnim);
}

static void spawnRider(Enemy* e, Scene* s, Vec3 at, bool flipped)
{
	SceneObject* o = sceneSpawnPooled(s, F(e)->riderPool, at);
	if (o && o->kind == OBJ_ENEMY) {
		Enemy* r = (Enemy*)o;
		Character* rc = C(r);
		riderSetup(r, s, flipped);
		charRepositionOutsideWalls(rc, s);
		enemySetRank(r, s, e->rank); // (survival: its motorcycle's rank)
		if (s->currentCameraBlock)
			camBlockAddToWave((CamBlock*)s->currentCameraBlock, o);
	}
	e->spawnDelayedRider = 0;
	C(e)->collisionMask &= (uint16_t)~COL_CAMERA;
}

// Moving off along its way (MoveInDirection), faster with its extra speed
static void motoRide(Enemy* e)
{
	Character* c = C(e);
	float n = e->currentExtraAttackSpeed > 0 ? e->currentExtraAttackSpeed : 0;
	float walk = c->cls->walkSpeed;
	float k = walk > 0 ? n / walk : walk;
	moveInDirection(e, 1.0f * (float)charHValue(c), 0.0f * (float)charHValue(c), walk + n, c->cls->walkAcceleration * (1.0f + k), true);
}

static void motoHide(Enemy* e, bool hide)
{
	Character* c = C(e);
	if (hide) {
		charStopAnimation(c);
		c->shadowVisible = false;
		c->canBeHurt = false;
	} else {
		charResumeAnimation(c);
		c->shadowVisible = true; // (ToggleShadow(HasShadow))
		c->canBeHurt = true;
	}
}

// FootMotorcycle's own states, and its takes on the base ones (false: the base state runs as it is)
static bool motoRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (st) {
	case ENEMY_PENDING:
	case ENEMY_ROAMING:
		if (st == ENEMY_PENDING)
			statePending(e, s, step, dt);
		else
			stateRoaming(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			motoHide(e, true);
		else if (step == STEP_DESTRUCTOR)
			motoHide(e, false);
		return true;
	case ENEMY_SEEKING:
		switch (step) {
		case STEP_CONSTRUCTOR:
			motoHide(e, true);
			break;
		case STEP_TICK:
			if (e->target)
				changeState(e, s, tryStartAttack(e, false) ? MOTO_ATTACK_WARNING : ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			motoHide(e, false);
			charSetBodyEnabled(c, s, true);
			break;
		}
		return true;
	case ENEMY_IDLE:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->speed = c->accel = c->maxSpeed = (Vec3){ 0, 0, 0 };
			play(e, getIdleAnim(c));
			charStopAnimation(c);
			c->shadowVisible = false;
			charSetBodyEnabled(c, s, false);
			c->canBeHurt = false;
			c->currentAttack = NULL;
			c->currentAttackDamage.valid = false;
			break;
		case STEP_TICK:
			updateTarget(e, s);
			if (tryStartAttack(e, false))
				changeState(e, s, MOTO_ATTACK_WARNING);
			break;
		case STEP_DESTRUCTOR:
			c->canBeHurt = true;
			charSetBodyEnabled(c, s, true);
			charResumeAnimation(c);
			c->shadowVisible = true;
			break;
		}
		return true;
	case ENEMY_ATTACK_DEFAULT:
		stateAttackDefault(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			motoRide(e);
			e->hasAttackCooldownOverride = true;
			float k = e->currentCooldownSpeedFactor > 1 ? e->currentCooldownSpeedFactor : 1;
			e->attackCooldownOverride = f->attackCooldown[s->difficulty] / k;
			c->hasAttackLoopTimer = false;
			e->isFirstAttack = false;
		} else if (step == STEP_TICK) {
			float cx = s->camera->x;
			if (!c->obj.visibleOnScreen &&
			    ((c->obj.flipped && pos(e).x < cx) || (!c->obj.flipped && pos(e).x > cx + (float)CAMERA_FRAME_W))) {
				if (f->attackOnceAndDisappear) {
					despawn(e, s); // EnemySpawn.Despawn
					break;
				}
				float x = e->currentExtraAttackSpeed + f->extraAttackSpeedIncrease;
				e->currentExtraAttackSpeed = x < f->extraAttackSpeedMax ? x : f->extraAttackSpeedMax;
				float k = e->currentCooldownSpeedFactor + f->cooldownSpeedFactorIncrease;
				e->currentCooldownSpeedFactor = k < f->cooldownSpeedFactorMax ? k : f->cooldownSpeedFactorMax;
				changeState(e, s, ENEMY_IDLE);
			} else {
				scenePlaySound(s, f->rollSoundLoop);
				if (c->col.correction.x != 0)
					despawn(e, s); // (a stuck one is despawned)
			}
		}
		return true;
	case MOTO_ATTACK_WARNING:
		switch (step) {
		case STEP_CONSTRUCTOR: {
			if (e->isFirstAttack) {
				charFaceObject(c, e->target ? &e->target->c.obj : NULL);
			} else if (e->target) {
				if (f->aimAtPlayer) {
					float y = e->target->c.obj.pos.y;
					if (f->boundsY.min != 0 || f->boundsY.max != 0)
						y = y < f->boundsY.min ? f->boundsY.min : y > f->boundsY.max ? f->boundsY.max : y;
					c->obj.pos.y = y;
				}
				c->obj.flipped = !c->obj.flipped;
			}
			c->obj.pos.x = c->obj.flipped ? s->camera->x + (float)CAMERA_FRAME_W + f->attackStartOffset
			                              : s->camera->x - f->attackStartOffset;
			e->warning.visible = true;
			float speed = e->currentCooldownSpeedFactor > 1 ? e->currentCooldownSpeedFactor : 1;
			warningPlay(e, pos(e).x > s->camera->x + CAMERA_FRAME_W / 2.0f, speed);
			c->canBeHurt = false;
			break;
		}
		case STEP_TICK:
			if (e->warning.set)
				animatorTick(&e->warning, dt);
			if (!e->warning.set || e->warning.finished)
				changeState(e, s, MOTO_PRE_ATTACK);
			break;
		case STEP_DESTRUCTOR:
			e->warning.visible = false;
			c->canBeHurt = true;
			break;
		}
		return true;
	case MOTO_PRE_ATTACK:
		if (step == STEP_CONSTRUCTOR) {
			motoRide(e);
			c->localTimer = f->attackDelay;
		} else if (step == STEP_TICK) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, ENEMY_ATTACK_DEFAULT);
			scenePlaySound(s, f->rollSoundLoop);
			if (c->col.correction.x != 0)
				enemySetActive(e, s, false);
		}
		return true;
	case MOTO_SLIDING:
		switch (step) {
		case STEP_CONSTRUCTOR: {
			float n = c->cls->walkSpeed + (e->currentExtraAttackSpeed > 0 ? e->currentExtraAttackSpeed : 0);
			c->speed = (Vec3){ (float)charHValue(c) * n, 0, c->maxSpeed.z };
			c->maxSpeed = (Vec3){ 0, 0, 0 };
			c->accel = (Vec3){ 1.0f * f->slidingDeceleration, 0.0f * f->slidingDeceleration, 0.0f * f->slidingDeceleration };
			if (c->pendingHit.valid)
				charStartNormalHit(c, s, false);
			e->spawnDelayedRider = 0;
			play(e, f->slideAnim);
			spawnRider(e, s, (Vec3){ pos(e).x + f->riderSpawnOffset[0], pos(e).y + f->riderSpawnOffset[1],
			                         pos(e).z + f->riderSpawnOffset[2] },
			           c->obj.flipped);
			break;
		}
		case STEP_TICK:
			if (c->speed.x == 0 && e->spawnDelayedRider <= 0) {
				charExplodeOnCharacters(s, &c->obj, e->specialAttack, pos(e), f->explosionRadius, ATTACK_TARGET_PLAYERS);
				charStartDeathFX(c, s);
				scenePlaySound(s, f->explodeSound);
				enemySetActive(e, s, false);
			}
			break;
		case STEP_DESTRUCTOR:
			e->spawnDelayedRider = 0;
			charStopNormalHit(c, false);
			break;
		}
		return true;
	default:
		return false;
	}
	return false;
}
