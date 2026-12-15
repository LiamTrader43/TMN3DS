// RoadkillRodney (an EnemySpawnGroupWander): the robot that wanders between spots at the screen's edges, hits
// whoever comes into its reach with a looping melee attack, and lassoes players a little further off, reeling them
// in for repeated damage until they struggle free. Included at the end of enemy.c.

// ---- GroupHorizontalWanderManager (static in the game: one for every wanderer) ----

enum { WANDER_LEFT, WANDER_RIGHT };
enum { WANDER_TOP, WANDER_MIDDLE, WANDER_BOTTOM };
static bool  gWanderTokens[2][3];
static float gWanderOffsets[3]; // WanderScreenOffsetPosition Top, Middle, Bottom (0: the defaults)

void enemySnapStatics(void)
{
	SNAP_STATIC(gWanderTokens, bool);
	SNAP_STATIC(gWanderOffsets, float);
}

void enemyResetWanderSpots(void)
{
	memset(gWanderTokens, 0, sizeof(gWanderTokens));
	memset(gWanderOffsets, 0, sizeof(gWanderOffsets));
}

void enemySetWanderScreenOffsets(float top, float middle, float bottom)
{
	gWanderOffsets[0] = top;
	gWanderOffsets[1] = middle;
	gWanderOffsets[2] = bottom;
}

static void wanderPosition(const Scene* s, int side, int height, float* x, float* y)
{
	static const float defaults[3] = { 184.0f, 208.0f, 232.0f };
	*x = side == WANDER_LEFT ? s->camera->x + 32.0f : s->camera->x + (float)CAMERA_FRAME_W - 32.0f;
	*y = s->camera->y + (gWanderOffsets[height] > 0 ? gWanderOffsets[height] : defaults[height]);
}

// GetToken: a free height on that side (a coin toss picks whether to look from the top down, or from the
// bottom up to the middle), not the excluded one; -1 if none.
static int wanderGetToken(Scene* s, int side, int exclude)
{
	int height = -1;
	if (sceneRandomDouble(s, "GroupHorizontalWanderManager.GetToken") < 0.5) {
		for (int i = 0; i < 3; i++)
			if (exclude != i && !gWanderTokens[side][i]) {
				height = i;
				break;
			}
	} else {
		for (int i = 2; i > 0; i--)
			if (!gWanderTokens[side][i] && exclude != i) {
				height = i;
				break;
			}
	}
	if (height >= 0)
		gWanderTokens[side][height] = true;
	return height;
}

static void wanderReleaseToken(Enemy* e)
{
	if (e->wanderHasToken)
		gWanderTokens[e->wanderSide][e->wanderHeight] = false;
}

// GroupHorizontalWanderManager.Start: off from where it stands to its spot
static void wanderStart(Enemy* e, const Scene* s)
{
	if (!e->wanderHasToken)
		return;
	e->wanderStart[0] = pos(e).x;
	e->wanderStart[1] = pos(e).y;
	wanderPosition(s, e->wanderSide, e->wanderHeight, &e->wanderDest[0], &e->wanderDest[1]);
}

static bool wanderHasReachedDestination(const Enemy* e)
{
	if (!e->wanderHasToken)
		return false;
	if (charHasCollidedWithPlayfieldOnX(&e->c) || charHasCollidedWithPlayfieldOnY(&e->c))
		return true;
	return dist2(e->wanderStart[0], e->wanderStart[1], pos(e).x, pos(e).y) >=
	       dist2(e->wanderStart[0], e->wanderStart[1], e->wanderDest[0], e->wanderDest[1]);
}

// ---- RoadkillRodney ----

enum {
	RODNEY_ATTACK_LOOP = 40, RODNEY_LASSO_ATTACK, RODNEY_LASSO_ATTACK_REMOTE, RODNEY_LASSO_GRAB, RODNEY_LASSO_GRAB_MISS,
	RODNEY_LASSO_ATTACK_RECOVERY, RODNEY_POST_ATTACK_IDLE, RODNEY_TURN, TURBO_GRENADE_DROP,
};

static bool isRodney(const Enemy* e)
{
	return e->data->e.kind == ENEMY_ROADKILL_RODNEY || e->data->e.kind == ENEMY_ROADKILL_RODNEY_TURBO ||
	       e->data->e.kind == ENEMY_ROADKILL_RODNEY_SURVIVAL;
}
static bool isRodneyTurbo(const Enemy* e) { return e->data->e.kind == ENEMY_ROADKILL_RODNEY_TURBO; }
static bool isRodneySurvival(const Enemy* e) { return e->data->e.kind == ENEMY_ROADKILL_RODNEY_SURVIVAL; }

// Animator.CurrentAnimationName (no flipped version, no replay)
static void setAnimationName(Enemy* e, const char* name)
{
	int i = animFind(C(e)->anim.set, name);
	if (i >= 0)
		animatorSetAnim(&C(e)->anim, i);
}

// Rectangle.OffsetExt(this): mirrored when facing left, then moved to it
static Rect offsetExt(const Enemy* e, Rect r)
{
	if (e->c.obj.flipped)
		r.x = -(r.w + r.x);
	return rectOffset(r, (int)pos(e).x, (int)pos(e).y);
}

// ParisMath.IntersectHitboxes
static bool intersectHitboxes(Rect a, float ya, Range da, Rect b, float yb, Range db)
{
	if (a.x < b.x + b.w && b.x < a.x + a.w) {
		float n = ya - (float)a.y, n2 = yb - (float)b.y;
		if (n > n2 - (float)b.h && n2 > n - (float)a.h && rangeIntersects(da, db))
			return true;
	}
	return false;
}

static bool hitsPlayer(const Enemy* e, Rect box, const AttackStats* attack, const Player* p)
{
	const Character* pc = &p->c;
	for (int i = 0; i < charVulnBoxCount(pc); i++)
		if (intersectHitboxes(box, pos(e).y, rangeOffset(attack->depth, pos(e).y), charVulnBox(pc, i, true), pc->obj.pos.y,
		                      charVulnBoxDepth(pc)))
			return true;
	return false;
}

static Rect lassoGrabBox(const Enemy* e)
{
	const LvlEnemyFields* f = F(e);
	Rect r = { (int)f->lassoGrabRange.min, (int)(0.0f - f->lassoGrabHeight), (int)(f->lassoGrabRange.max - f->lassoGrabRange.min),
	           (int)f->lassoGrabHeight };
	return offsetExt(e, r);
}

static bool testLassoAttackGrab(const Enemy* e, const Player* p)
{
	// (a mutated player: hit instead of grabbed)
	return p && (playerIsMutationApplied(p) || charCanCurrentlyBeGrabbed(&p->c)) && hitsPlayer(e, e->lassoBox, e->specialAttack, p);
}

// LassoObject: the rope's tiles from Rodney's anchor to the victim (or its full length, with a tip, on a miss).
// For a hit, length is the victim's x (measured from the rope's start).
static void lassoSetup(Enemy* e, float length, bool miss)
{
	Character* c = C(e);
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	float ax = 0, ay = 0;
	if (fr->anchorCount > 0) {
		const TanmAnchor* an = &c->anim.set->anchors[fr->anchorFirst];
		ax = (float)an->x;
		ay = (float)an->y;
	}
	e->lassoX = pos(e).x + (c->obj.flipped ? -ax : ax);
	e->lassoY = pos(e).y - 0.001f;
	e->lassoZ = pos(e).z - ay; // (Vector2.To3D: z is minus y)
	if (!miss)
		length -= e->lassoX;
	e->lassoFlipped = length < 0;
	e->lassoTileCount = e->lassoTileWidth > 0 ? (int)fabsf(length) / e->lassoTileWidth : 0;
	e->lassoMiss = miss;
	e->lasso.visible = true;
	e->lasso.paused = false;
}

static void lassoReset(Enemy* e)
{
	if (!e->lasso.set)
		return;
	int i = animFind(e->lasso.set, "LassoTile");
	animatorReset(&e->lasso);
	if (i >= 0)
		animatorSetAnim(&e->lasso, i);
	const TanmAnim* an = &e->lasso.set->anims[e->lasso.anim];
	e->lassoTileWidth = an->frameCount ? e->lasso.set->frames[an->firstFrame].rectW : 0;
	e->lassoTileCount = 0;
	e->lasso.visible = false; // (StopAnimation)
	e->lasso.paused = true;
}

static void startLassoGrabRecovery(Enemy* e, Scene* s) { changeState(e, s, RODNEY_LASSO_ATTACK_RECOVERY); }

void enemyOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim)
{
	if (isWhip(e)) {
		whipOnSpecialGrabVictimInterrupt(e, s, victim);
		return;
	}
	if (isJumperGrabber(e)) {
		if (victim)
			jumperOnSpecialGrabVictimInterrupt(e, s);
		return;
	}
	if (isMouserModel3(e)) {
		if (victim)
			mm3OnSpecialGrabVictimInterrupt(e, s);
		return;
	}
	if (e->boss && isLeatherhead(e)) {
		if (victim)
			leatherheadOnSpecialGrabVictimInterrupt(e, s);
		return;
	}
	extern bool superShredderGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim);
	if (superShredderGrabVictimInterrupt(e, s, victim))
		return;
	if (e->boss && isRatKing(e)) {
		if (victim)
			ratKingOnSpecialGrabVictimInterrupt(e, s);
		return;
	}
	if (e->boss && isSlash(e)) {
		if (victim)
			slashOnSpecialGrabVictimInterrupt(e, s);
		return;
	}
	if (victim && inState(e, RODNEY_LASSO_GRAB) && !isKO(e)) {
		C(e)->wasStateInterrupted = false;
		startLassoGrabRecovery(e, s);
	}
}

// The lasso's throw ends: on someone it holds them, otherwise it misses (message 67 to itself)
static void lassoAttackTick(Enemy* e, Scene* s, float dt)
{
	Character* c = C(e);
	if (animIs(e, c->currentAttack->anim) && c->anim.finished) {
		e->lassoBox = lassoGrabBox(e);
		e->hasLassoBox = true;
		if (testLassoAttackGrab(e, e->target)) {
			if (playerIsMutationApplied(e->target)) { // (a mutation's hurt by it, the lasso comes back)
				charApplyAttackDirect(&e->target->c, s, e->target->c.obj.pos, &c->currentAttackDamage, -1);
				changeState(e, s, RODNEY_LASSO_ATTACK_RECOVERY);
			} else {
				changeState(e, s, RODNEY_LASSO_GRAB);
			}
		} else
			changeState(e, s, RODNEY_LASSO_GRAB_MISS);
	} else {
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
	}
}

// RoadkillRodneyTurbo.ShootProjectileAttack: its grenades, all around it
static bool turboShoot(Enemy* e, Scene* s)
{
	if (!isRodneyTurbo(e) && !isRodneySurvival(e))
		return false;
	Character* c = C(e);
	const AttackStats* cur = c->currentAttack;
	if (!cur || cur->projectileAttack < 0)
		return true;
	const AttackStats* pa = attackAt(s->attacks, cur->projectileAttack);
	// (RoadkillRodneySurvival: CurrentGrenadeCount, its rank's)
	int n = !isRodneySurvival(e) ? F(e)->grenadeCount
	        : e->rank == 2 ? F(e)->grenadeCountRank2 : e->rank == 3 ? F(e)->grenadeCountRank3 : 0;
	for (int i = 0; i < n; i++) {
		float radian = (float)i * ((float)3.14159265358979323846 * 2.0f) / (float)n + (float)3.14159265358979323846 / 4.0f;
		float x = (float)cos((double)radian), y = (float)sin((double)radian); // (ParisMath.Vector2FromAngle)
		if (fabsf(x) < 1E-07f)
			x = 0;
		if (fabsf(y) < 1E-07f)
			y = 0;
		projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), (Vec3){ x, y, 1.0f });
	}
	return true;
}

static void rodneyRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (st) {
	case TURBO_GRENADE_DROP: // RoadkillRodneyTurbo.StateGrenadeDrop (RoadkillRodneySurvival's: its rank's drop)
		if (step == STEP_CONSTRUCTOR) {
			c->currentAttack = isRodneySurvival(e) && e->rank != 2 ? e->specialAttack3 : e->specialAttack2;
			if (isFullyOnScreen(e, s))
				c->collisionMask |= COL_CAMERA;
		} else if (step == STEP_DESTRUCTOR && !gSurvival) {
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		}
		baseStateAttack(e, s, step, dt);
		break;
	case RODNEY_ATTACK_LOOP:
		if (step == STEP_CONSTRUCTOR) {
			c->currentAttack = e->defaultAttack;
			int i = animFind(c->anim.set, c->currentAttack->animLoop);
			float d = 0;
			if (i >= 0) {
				const TanmAnim* an = &c->anim.set->anims[i];
				for (int k = 0; k < an->frameCount; k++)
					d += c->anim.set->frames[an->firstFrame + k].duration;
			}
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = d * (float)f->attackAnimationLoopCount;
			if (isFullyOnScreen(e, s))
				c->collisionMask |= COL_CAMERA;
		} else if (step == STEP_DESTRUCTOR && !gSurvival) {
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		}
		baseStateAttack(e, s, step, dt);
		break;
	case RODNEY_LASSO_ATTACK:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = e->specialAttack;
			e->hasIntendedLassoLength = false;
			if (e->target) {
				e->intendedLassoLength = e->target->c.obj.pos.x - pos(e).x;
				e->hasIntendedLassoLength = true;
				startAttack(e, s);
			}
			e->hasLassoBox = false;
			break;
		case STEP_TICK:
			lassoAttackTick(e, s, dt);
			break;
		case STEP_DESTRUCTOR:
			enemyStopAttack(c, s, c->nextState == RODNEY_LASSO_GRAB);
			break;
		}
		break;
	case RODNEY_LASSO_GRAB:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = e->specialAttack;
			setAnimationName(e, c->currentAttack->animLoop);
			if (e->target) {
				lassoSetup(e, e->target->c.obj.pos.x, false);
				playerStartLassoGrab(e->target, e, c->currentAttack, f->lassoGrabDamageDelay, f->lassoGrabDamageRepetitions);
				e->snapToPositionY = e->target->c.obj.pos.y;
				float dy = e->target->c.obj.pos.y - pos(e).y;
				e->snapToPositionDir = (float)((dy > 0) - (dy < 0));
				c->speed.y = f->snapToPositionSpeed * e->snapToPositionDir;
				c->maxSpeed.y = c->speed.y;
			}
			c->wasStateInterrupted = true;
			break;
		case STEP_TICK:
			if (!e->target)
				startLassoGrabRecovery(e, s);
			break;
		case STEP_POSTTICK:
			if ((e->snapToPositionDir > 0 && pos(e).y >= e->snapToPositionY) ||
			    (e->snapToPositionDir < 0 && pos(e).y <= e->snapToPositionY)) {
				c->obj.pos.y = e->snapToPositionY;
				e->snapToPositionDir = 0;
				c->speed.y = 0;
				c->maxSpeed.y = 0;
			}
			break;
		case STEP_DESTRUCTOR:
			if (c->wasStateInterrupted && e->target)
				playerInterruptLassoGrab(e->target);
			lassoReset(e);
			enemyStopAttack(c, s, false);
			break;
		}
		break;
	case RODNEY_LASSO_GRAB_MISS:
		switch (step) {
		case STEP_CONSTRUCTOR: {
			setAnimationName(e, e->specialAttack->animLoop);
			float length = e->hasIntendedLassoLength ? e->intendedLassoLength
			                                         : sceneRandomFloat(s, "Range.GetRandomFloat", f->lassoGrabRange.min, f->lassoGrabRange.max);
			lassoSetup(e, length, true);
			c->localTimer = f->lassoGrabMissDuration;
			break;
		}
		case STEP_TICK:
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, RODNEY_LASSO_ATTACK_RECOVERY);
			break;
		case STEP_DESTRUCTOR:
			lassoReset(e);
			break;
		}
		break;
	case RODNEY_LASSO_ATTACK_RECOVERY:
		if (step == STEP_CONSTRUCTOR)
			setAnimationName(e, e->specialAttack->animRecovery);
		else if (step == STEP_TICK && c->anim.finished)
			changeState(e, s, RODNEY_POST_ATTACK_IDLE);
		break;
	case RODNEY_POST_ATTACK_IDLE:
		if (step == STEP_CONSTRUCTOR) {
			play(e, c->cls->idleAnim);
			c->localTimer = f->postAttackIdleDuration;
		} else if (step == STEP_TICK) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, ENEMY_ROAMING);
		}
		break;
	case RODNEY_TURN:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			play(e, "Turnaround");
			wanderReleaseToken(e);
			e->selectNewWanderSpot = true;
			c->wasStateInterrupted = true;
			break;
		case STEP_TICK:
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
		break;
	default:
		break; // (LassoAttackRemote: online only)
	}
}

// RoadkillRodney.StateIdle: off to a wander spot (the other side, at another height, once it has one)
static void rodneyStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		play(e, c->cls->idleAnim);
	} else if (step == STEP_TICK) {
		if (e->selectNewWanderSpot || !e->wanderHasToken) {
			bool right = !e->wanderHasToken ? !c->obj.flipped : e->wanderSide != WANDER_RIGHT;
			int side = right ? WANDER_RIGHT : WANDER_LEFT;
			int height = wanderGetToken(s, side, e->wanderHasToken ? e->wanderHeight : -1);
			e->wanderHasToken = height >= 0;
			if (height >= 0) {
				e->wanderSide = side;
				e->wanderHeight = height;
			} else {
				height = wanderGetToken(s, side, -1);
				e->wanderHasToken = height >= 0;
				e->wanderSide = side;
				e->wanderHeight = height;
			}
			if (e->wanderHasToken) {
				e->selectNewWanderSpot = false;
				changeState(e, s, ENEMY_ROAMING);
			}
		} else {
			changeState(e, s, ENEMY_ROAMING);
		}
	}
}

// RoadkillRodney.StateRoaming: walking to its spot, it attacks whoever's within its melee reach, or lassoes a
// player a little further off (one nobody's attacking); there, it turns around.
static void rodneyStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		wanderStart(e, s);
		break;
	case STEP_TICK: {
		if (!e->wanderHasToken) {
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		float dx = e->wanderDest[0] - pos(e).x, dy = e->wanderDest[1] - pos(e).y;
		if (dx != 0 || dy != 0)
			normalize(&dx, &dy);
		walkInDirection(e, dx, dy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
		if (charHasCollidedWithPlayfieldOnX(c)) {
			float sy = (float)((dy > 0) - (dy < 0));
			walkInDirection(e, 0.0f * sy, 1.0f * sy, c->cls->walkSpeed * enemyMoveFactor(e), c->cls->walkAcceleration * enemyMoveFactor(e), true);
		}
		Player* t = NULL;
		Rect reach = offsetExt(e, charGetAttackReach(c, e->defaultAttack));
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = s->players[i];
			if (charIsDead(&p->c) || p->c.state == 62 || p->c.state == 63)
				continue;
			if (hitsPlayer(e, reach, e->defaultAttack, p))
				t = p;
		}
		setTarget(e, s, t);
		if (tryStartAttack(e, false)) {
			changeState(e, s, RODNEY_ATTACK_LOOP);
			break;
		}
		t = NULL;
		e->lassoBox = lassoGrabBox(e);
		e->hasLassoBox = true;
		for (int i = 0; i < s->playerCount; i++)
			if (testLassoAttackGrab(e, s->players[i])) {
				t = s->players[i];
				break;
			}
		setTarget(e, s, t);
		if (e->target && !playerIsMutationApplied(e->target) && ring(e->target)->tokenHolderCount == 0 && tryStartAttack(e, false))
			changeState(e, s, RODNEY_LASSO_ATTACK);
		break;
	}
	case STEP_POSTTICK:
		if (e->wanderHasToken && wanderHasReachedDestination(e))
			changeState(e, s, RODNEY_TURN);
		break;
	}
	// RoadkillRodneySurvival.StateRoaming (after Rodney's): ranked, its grenades every so often (its rank's delay)
	if (isRodneySurvival(e) && step == STEP_TICK && !c->stateChanged && e->rank > 1 && e->grenadeDropTimer > 0) {
		e->grenadeDropTimer -= dt;
		if (e->grenadeDropTimer <= 0 && isReadyToAttack(e)) {
			if (isFullyOnScreen(e, s))
				changeState(e, s, TURBO_GRENADE_DROP);
			const Range* r = e->rank == 2 ? &F(e)->grenadeDropDelayRank2 : &F(e)->grenadeDropDelayRank3;
			e->grenadeDropTimer = sceneRandomFloat(s, "RoadkillRodneySurvival.StateRoaming", r->min, r->max);
		}
	}
	// RoadkillRodneyTurbo.StateRoaming (after Rodney's): its grenades every so often, when it's all on screen
	if (isRodneyTurbo(e) && step == STEP_TICK && !c->stateChanged) {
		e->grenadeDropTimer -= dt;
		if (e->grenadeDropTimer <= 0 && isReadyToAttack(e)) {
			if (isFullyOnScreen(e, s))
				changeState(e, s, TURBO_GRENADE_DROP);
			e->grenadeDropTimer = sceneRandomFloat(s, "RoadkillRodneyTurbo.StateRoaming", F(e)->grenadeDropDelay.min,
			                                       F(e)->grenadeDropDelay.max);
		}
	}
}

// RoadkillRodney.ApplyPushback: hit, it hops up too
static void rodneyAfterApplyPushback(Character* c, Character* instigator)
{
	Enemy* e = (Enemy*)c;
	if (!isRodney(e) || !instigator)
		return;
	c->speed.z = F(e)->pushbackVerticalSpeed;
	c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
	c->accel.z = charGravityAccel(c);
}
