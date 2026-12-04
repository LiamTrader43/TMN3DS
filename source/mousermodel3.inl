// MouserModel3: the big robot mouser. It pounces toward its slot, every few pounces a jump attack that slams down
// from high up; a player within its arms' reach gets grabbed by its extending claw, pulled in, swung round and
// thrown. Its wreck lets out mousers. Included at the end of enemy.c.

enum { MM3_GRAB_ANTIC = 40, MM3_GRAB_ANTIC_REMOTE, MM3_GRAB_ANTIC_RECOVERY, MM3_GRAB, MM3_GRAB_END, MM3_HOP_IN,
       MM3_JUMP_ATTACK_RECOVERY, MM3_JUMP_ADJUST_TO_GRAB };
enum { MM3_ARMS_INACTIVE, MM3_ARMS_EXTENDING, MM3_ARMS_RETRACTING };

typedef struct MouserModel3State {
	// Its arms (ArmObject: a tile drawn so many times behind the claw at its tip)
	Animator arms;
	Vec3     armsPos;
	bool     armsFlipped;
	int      armsTileCount, armsSpriteWidth;
	int      armsState;
	float    armsLength;
	// Its pounces and jump attack
	int      jumpCount;
	float    jumpDelayTimer;
	bool     isJumpAttack;
	float    pounceDir[2];
	float    currentVerticalJumpSpeed;
	bool     hasBeenFullyVisible;
	// Its grab
	float    grabRecoveryTimer;
	bool     hasGrabbedPlayer, hasThrownPlayer;
	int      swingCount;
	Player*  grabTarget;
	Player*  playerToThrowTo; // (GetPlayerInCone's, at its grab's end)
	// Its jump attack's Trail (Trail(2, 0.05, 1): drawing only): on, its extra time, MotionTrail's items (oldest first)
	bool     trailActive;
	float    trailExtraTimer, trailTimer;
	struct { bool visible; float x, y; uint32_t frame; bool flipped; } trailItems[2];
	int      trailCount, trailFirst;
} MouserModel3State;

static bool isMouserModel3(const Enemy* e) { return F(e)->kind == ENEMY_MOUSER_MODEL3; }
bool enemyIsMouserModel3(const Enemy* e) { return isMouserModel3(e); }
static MouserModel3State* MM3(Enemy* e) { return e->mm3; }

// TintedFlashAnimation MouserModel3JumpAttack: a red flash at the top of its jump attack
static uint8_t kMM3JumpAttackColors[2][4] = { { 255, 0, 0, 255 }, { 0, 0, 0, 0 } };
static const FlashAnim kMM3JumpAttackFlash = { 0.03f, FLASH_MODE_FLASH, 2, kMM3JumpAttackColors };

static void mm3Init(Enemy* e, const AnimSet* set)
{
	e->mm3 = calloc(1, sizeof(MouserModel3State));
	if (e->mm3)
		animatorInit(&e->mm3->arms, set); // (ArmObject: its owner's set)
}

// ---- Arms ----

// ArmObject.TileLength (ArmsCurrentTileLength)
static float mm3ArmsTileLength(const MouserModel3State* m)
{
	return (float)(m->armsTileCount * m->armsSpriteWidth) * (m->armsFlipped ? -1.0f : 1.0f);
}

float enemyMouserModel3ArmsTileLength(const Enemy* e) { return e->mm3 ? mm3ArmsTileLength(e->mm3) : 0; }

// The arms' attack boxes join the mouser's while they extend (GetAttackBoxCount / GetAttackBox)
static void mm3UpdateArmBoxes(Enemy* e)
{
	MouserModel3State* m = MM3(e);
	Character* c = C(e);
	if (m->armsState == MM3_ARMS_EXTENDING) {
		c->boxAnimator = &m->arms;
		c->boxAnimFlipped = m->armsFlipped;
		c->boxAnimPos[0] = m->armsPos.x;
		c->boxAnimPos[1] = m->armsPos.y - m->armsPos.z;
	} else {
		c->boxAnimator = NULL;
	}
}

// ArmObject.Reset: its tile's width noted, the open claw on, hidden
static void mm3ArmsReset(Enemy* e)
{
	MouserModel3State* m = MM3(e);
	animatorReset(&m->arms);
	m->armsFlipped = false;
	int tile = animFind(m->arms.set, "Arm");
	animatorSetAnim(&m->arms, tile);
	m->armsSpriteWidth = tile >= 0 ? m->arms.set->frames[m->arms.set->anims[tile].firstFrame].rectW : 0;
	animatorSetAnim(&m->arms, animFind(m->arms.set, "Claw"));
	m->armsTileCount = 0;
	animatorStop(&m->arms);
}

// ArmObject.Update: so many tiles out from its owner's first anchor
static void mm3ArmsUpdate(Enemy* e, float length)
{
	MouserModel3State* m = MM3(e);
	Character* c = C(e);
	if (m->armsSpriteWidth > 0)
		m->armsTileCount = (int)fabsf(length) / m->armsSpriteWidth;
	const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
	float ax = 0, ay = 0;
	if (fr->anchorCount > 0) {
		ax = (float)c->anim.set->anchors[fr->anchorFirst].x;
		ay = (float)c->anim.set->anchors[fr->anchorFirst].y;
	}
	float h = m->armsFlipped ? -1.0f : 1.0f;
	m->armsPos = (Vec3){ pos(e).x + (c->obj.flipped ? -ax : ax) + (float)(m->armsTileCount * m->armsSpriteWidth) * h,
	                     pos(e).y + 0.001f, pos(e).z - ay };
}

// ArmObject.Render's inputs: its animator (the claw), where it is, which way, how many tiles of what width behind it
bool enemyMouserModel3Arms(const Enemy* e, const Animator** anim, Vec3* p, bool* flipped, int* tiles, int* tileWidth)
{
	const MouserModel3State* m = e->mm3;
	if (!m || !m->arms.set || !m->arms.visible)
		return false;
	*anim = &m->arms;
	*p = m->armsPos;
	*flipped = m->armsFlipped;
	*tiles = m->armsTileCount;
	*tileWidth = m->armsSpriteWidth;
	return true;
}

// MouserModel3.OnGrabbedPlayer: the claw closes, the arms pull back in
void enemyMouserModel3OnGrabbedPlayer(Enemy* e)
{
	MouserModel3State* m = MM3(e);
	animatorSetAnim(&m->arms, animFind(m->arms.set, "Clawclosed"));
	m->armsState = MM3_ARMS_RETRACTING;
	mm3UpdateArmBoxes(e);
}

// The arms going out and back in (true: they're back)
static bool mm3TickArms(Enemy* e, float dt)
{
	MouserModel3State* m = MM3(e);
	const LvlEnemyFields* f = F(e);
	bool back = false;
	if (m->armsState == MM3_ARMS_EXTENDING) {
		m->armsLength += f->armsExtensionSpeed * dt;
		if (m->armsLength > f->armsLength.max) {
			m->armsLength = f->armsLength.max;
			m->armsState = MM3_ARMS_RETRACTING;
		}
		mm3ArmsUpdate(e, m->armsLength);
	} else if (m->armsState == MM3_ARMS_RETRACTING) {
		m->armsLength -= f->armsRetractionSpeed * dt;
		if (m->armsLength <= 0) {
			m->armsLength = 0;
			m->armsState = MM3_ARMS_INACTIVE;
			animatorStop(&m->arms); // (ArmObject.Stop)
			back = true;
		}
		mm3ArmsUpdate(e, m->armsLength);
	}
	mm3UpdateArmBoxes(e);
	return back;
}

// ---- Seeking: pounces ----

// MouserModel3.ProcessMessage(113): a pounce starts
static void mm3StartPounce(Enemy* e, float vx, float vy)
{
	Character* c = C(e);
	c->speed = (Vec3){ 0, 0, 0 };
	c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	MM3(e)->pounceDir[0] = vx;
	MM3(e)->pounceDir[1] = vy;
	play(e, "Pouncestart");
}

// MouserModel3.HandleSeekMovement: it pounces its way there, every so many a jump attack
static void mm3HandleSeekMovement(Enemy* e, Scene* s, float dt, float* outX, float* outY)
{
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	const LvlEnemyFields* f = F(e);
	*outX = *outY = 0;
	if (c->turningAround || !e->hasSeekDestination)
		return;
	float vx = e->seekDestination[0] - pos(e).x, vy = e->seekDestination[1] - pos(e).y;
	normalize(&vx, &vy);
	*outX = vx;
	*outY = vy;
	const char* idle = getIdleAnim(c);
	m->jumpDelayTimer -= dt;
	if (m->jumpDelayTimer < 0 && animIs(e, idle)) {
		if (vx == 0 || c->obj.flipped == (vx < 0)) {
			m->jumpCount++;
			m->isJumpAttack = false;
			if (m->jumpCount > f->jumpsUntilPounce) {
				m->isJumpAttack = true;
				m->currentVerticalJumpSpeed = f->jumpAttackVerticalSpeed;
				m->jumpCount = 0;
			}
			mm3StartPounce(e, vx, vy);
			return;
		}
		charTurnToFacePosition(c, (Vec3){ e->seekDestination[0], e->seekDestination[1], 0 });
	}
	if (isOnGround(e) && !c->turningAround && !animIs(e, idle) && !animIs(e, "Pouncestart") && !animIs(e, "Pounceland")) {
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, "Pounceland");
		spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
	}
	if (c->anim.finished) {
		if (animIs(e, "Pouncestart")) {
			moveInDirection(e, m->pounceDir[0], m->pounceDir[1], c->cls->walkSpeed, 0, true);
			c->speed.z = m->currentVerticalJumpSpeed;
			play(e, "Pounceloop");
		} else if (animIs(e, "Pounceland")) {
			play(e, idle);
			m->jumpDelayTimer = f->jumpDelay;
		}
	}
	if (m->isJumpAttack && c->speed.z < 10 && animIs(e, "Pounceloop"))
		changeState(e, s, ENEMY_ATTACK_DEFAULT);
}

// ---- Grab and throw ----

// MouserModel3.ThrowTarget: the player it swung round, thrown from its "ThrowPoint" that way
static void mm3ThrowTarget(Enemy* e, float dirX, float dirY)
{
	MouserModel3State* m = MM3(e);
	Character* c = C(e);
	m->hasGrabbedPlayer = false;
	m->hasThrownPlayer = true;
	Player* t = m->grabTarget;
	if (!t)
		return;
	float rx, ry;
	ratKingAnchor(e, "ThrowPoint", &rx, &ry); // (TryGetAnchorPointByName: none, zero)
	Vec3 v = { rx - pos(e).x, 0, -(ry - pos(e).y) };
	const AttackStats* a = e->specialAttack2;
	DamageInfo dmg = damageInfoGenerate(a, &c->obj);
	Impulse h = a->knockdownHorizontalImpulse, v2 = a->knockdownVerticalImpulse;
	Impulse depth = { h.speed * dirY, h.deceleration * dirY };
	h.speed *= fabsf(dirX);
	h.deceleration *= fabsf(dirX);
	static const float factors[2] = { 1, 1 };
	playerStartThrown(t, c, (Vec3){ pos(e).x + v.x, pos(e).y + v.y, pos(e).z + v.z }, c->obj.flipped ? -1.0f : 1.0f, h, v2,
	                  factors, depth, &dmg);
	playerEndMouserModel3Grab(t, &dmg);
}

// MouserModel3.ThrowPlayer: ahead, or at the player to throw to if it's still in the cone
static void mm3ThrowPlayer(Enemy* e)
{
	if (!MM3(e)->grabTarget)
		return;
	float dx, dy;
	throwDirection(e, MM3(e)->playerToThrowTo, F(e)->mm3ThrowRange, F(e)->mm3ThrowAngle, &dx, &dy);
	mm3ThrowTarget(e, dx, dy);
}

// MouserModel3.SpawnMouser: one of the mousers out of its wreck, jumping off its way (into the camera's wave)
static void mm3SpawnMouser(Enemy* e, Scene* s, Vec3 p, bool flipped)
{
	const LvlEnemyFields* f = F(e);
	Enemy* mo = (Enemy*)sceneSpawnPooled(s, f->deathMouserPool, p);
	if (!mo)
		return;
	float h = mo->c.obj.flipped ? -1.0f : 1.0f; // (its HorizontalValue before it's turned)
	mo->c.speed = (Vec3){ f->deathMouserSpawnSpeed[0] * h, f->deathMouserSpawnSpeed[1], f->deathMouserSpawnSpeed[2] };
	charRepositionOutsideWalls(&mo->c, s);
	enemySetRank(mo, s, e->rank); // (survival: its maker's rank)
	mo->trigger = TRIG_CAMERA_VIEW;
	mo->strategy = STRAT_JUMP;
	charSetFlipped(&mo->c, flipped);
	if (s->currentCameraBlock)
		camBlockAddToWave((CamBlock*)s->currentCameraBlock, &mo->c.obj);
}

// MouserModel3.AnimationMessageReceived (after the base's)
static bool mm3OnAnimationEvent(Enemy* e, Scene* s, const char* event)
{
	MouserModel3State* m = MM3(e);
	Character* c = C(e);
	if (!strcmp(event, "ThrowPlayer")) {
		mm3ThrowPlayer(e);
		return true;
	}
	if (!strcmp(event, "ExtendArms")) {
		if (m->armsState == MM3_ARMS_INACTIVE) {
			m->armsState = MM3_ARMS_EXTENDING;
			mm3ArmsReset(e);
			m->armsFlipped = c->obj.flipped; // (ArmObject.Start: its owner's facing, shown)
			m->arms.visible = true;
			mm3UpdateArmBoxes(e);
		}
		return true;
	}
	bool first = !strcmp(event, "SpawnMouser1");
	if (first || !strcmp(event, "SpawnMouser2")) {
		if (F(e)->deathMouserPool >= 0) {
			const TanmFrame* fr = &c->anim.set->frames[animatorFrame(&c->anim)];
			int index = first ? 0 : 1;
			float ax = 0, ay = 0;
			if (index < (int)fr->anchorCount) {
				ax = (float)c->anim.set->anchors[fr->anchorFirst + index].x;
				ay = (float)c->anim.set->anchors[fr->anchorFirst + index].y;
			}
			Vec3 p = { pos(e).x + (c->obj.flipped ? -ax : ax), pos(e).y + 0.001f, pos(e).z - ay };
			mm3SpawnMouser(e, s, p, first ? !c->obj.flipped : c->obj.flipped);
		}
		return true;
	}
	return false;
}

// MouserModel3.OnAttackOutcome: holding a player it ignores what its attacks do (true: replaced)
static bool mm3ReplacesAttackOutcome(Enemy* e) { return MM3(e)->hasGrabbedPlayer; }

// (after Character's) its arms' claw caught its target: it grabs them
static void mm3OnAttackOutcome(Enemy* e, const AttackResult* r)
{
	MouserModel3State* m = MM3(e);
	if (m->hasGrabbedPlayer || !r->valid || !r->victim || r->result != RESULT_HURT || e->c.currentAttack != e->specialAttack ||
	    r->victim->kind != OBJ_PLAYER || (Player*)r->victim != e->target || !charCanCurrentlyBeGrabbed(&((Player*)r->victim)->c))
		return;
	m->hasGrabbedPlayer = true;
	m->hasThrownPlayer = false;
	m->grabTarget = (Player*)r->victim;
	playerStartMouserModel3Grab(m->grabTarget, e, e->specialAttack, F(e)->mm3SwingMaxCount);
}

// MouserModel3.OnSpecialGrabVictimInterrupt: let go, back to idle
static void mm3OnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	if ((inState(e, MM3_GRAB) || inState(e, MM3_GRAB_ANTIC_REMOTE)) && !isKO(e))
		changeState(e, s, ENEMY_IDLE);
}

// ---- States ----

// ParisMath.IntersectHitboxes
static bool intersectHitboxesAt(Rect a, float posYA, Range depthA, Rect b, float posYB, Range depthB)
{
	if (!(a.x < b.x + b.w && b.x < a.x + a.w))
		return false;
	float na = posYA - (float)a.y, nb = posYB - (float)b.y;
	return na > nb - (float)b.h && nb > na - (float)a.h && depthB.min < depthA.max && depthA.min < depthB.max;
}

// Its grab check: a player within its arms' reach grabbed at, one nearly in line hopped toward (true: it did)
static bool mm3TryGrab(Enemy* e, Scene* s)
{
	const LvlEnemyFields* f = F(e);
	Character* c = C(e);
	Rect a = { (int)f->armsLength.min, (int)(0.0f - f->armsGrabHeight), (int)(f->armsLength.max - f->armsLength.min),
	           (int)f->armsGrabHeight };
	if (c->obj.flipped) // (OffsetExt(actor): flipped, then at its position)
		a.x = -(a.w + a.x);
	a.x += (int)pos(e).x;
	a.y += (int)pos(e).y; // (OffsetExt(Vector3): its height left out)
	Player* near = NULL;
	const AttackStats* grab = e->specialAttack;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = s->players[k];
		if (!p || charIsDead(&p->c) || p->c.cvt->isInStateKO(&p->c))
			continue;
		for (int i = 0; i < charVulnBoxCount(&p->c); i++) {
			Range da = rangeOffset(grab->depth, pos(e).y);
			Rect vb = charVulnBox(&p->c, i, true);
			Range db = charVulnBoxDepth(&p->c);
			if (intersectHitboxesAt(a, pos(e).y, da, vb, p->c.obj.pos.y, db)) {
				setTarget(e, s, p);
				changeState(e, s, MM3_GRAB_ANTIC);
				return true;
			}
			Range da2 = rangeOffset((Range){ grab->depth.min - 32, grab->depth.max + 32 }, pos(e).y);
			if (intersectHitboxesAt(a, pos(e).y, da2, vb, p->c.obj.pos.y, db)) {
				near = p;
				break;
			}
		}
	}
	if (near) {
		setTarget(e, s, near);
		changeState(e, s, MM3_JUMP_ADJUST_TO_GRAB);
		return true;
	}
	return false;
}

static void mm3StateGrabAntic(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		c->affectedByPassiveSpeed = false;
		c->currentAttack = e->specialAttack;
		c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		m->armsState = MM3_ARMS_INACTIVE;
		m->armsLength = 0;
		mm3UpdateArmBoxes(e);
		break;
	case STEP_TICK:
		if (mm3TickArms(e, dt)) {
			if (m->hasGrabbedPlayer)
				changeState(e, s, MM3_GRAB);
			else
				changeState(e, s, MM3_GRAB_ANTIC_RECOVERY); // (message 67 to itself)
		}
		return; // (no BaseStateAttack tick)
	case STEP_POSTTICK:
		if (!e->target) {
			changeState(e, s, MM3_GRAB_ANTIC_RECOVERY); // (message 67)
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->affectedByPassiveSpeed = true;
		animatorStop(&m->arms);
		m->armsLength = 0;
		m->armsState = MM3_ARMS_INACTIVE;
		mm3UpdateArmBoxes(e);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void mm3StateGrabAnticRecovery(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Idle");
		m->grabRecoveryTimer = F(e)->mm3GrabRecoveryTime;
		break;
	case STEP_TICK:
		m->grabRecoveryTimer -= dt;
		if (m->grabRecoveryTimer <= 0) {
			updateTarget(e, s);
			if (!e->slot)
				checkCombatRingSlot(e, s, dt);
			if (e->slot)
				changeState(e, s, ENEMY_SEEKING);
			break;
		}
		if (c->anim.finished)
			play(e, getIdleAnim(c));
		break;
	}
}

static void mm3StateGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmorNoKO = true;
		c->affectedByPassiveSpeed = false;
		play(e, "Grabretract");
		if (m->grabTarget)
			playerStartMouserModel3Swing(m->grabTarget);
		m->swingCount = 0;
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (!c->anim.finished)
			break;
		if (animIs(e, "Grabretract")) {
			play(e, "Grabspin");
			break;
		}
		m->swingCount++;
		if (m->swingCount >= F(e)->mm3SwingMaxCount)
			changeState(e, s, MM3_GRAB_END);
		else
			animatorReplay(&c->anim);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		c->affectedByPassiveSpeed = true;
		m->hasGrabbedPlayer = false;
		break;
	}
}

static void mm3StateGrabEnd(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		// (toward a player to throw at, or the middle of the screen)
		m->playerToThrowTo = grabEndTurnToThrow(e, s, m->grabTarget, F(e)->mm3ThrowRange, F(e)->mm3ThrowAngle);
		if (m->grabTarget)
			playerPreEndMouserModel3Grab(m->grabTarget);
		c->hasArmor = true;
		c->affectedByPassiveSpeed = false;
		play(e, "Grabthrow");
		m->hasThrownPlayer = false;
		c->wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		if (c->anim.finished) {
			c->wasStateInterrupted = false;
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->affectedByPassiveSpeed = true;
		if (c->wasStateInterrupted && !m->hasThrownPlayer)
			mm3ThrowPlayer(e);
		break;
	}
}

static void mm3StateJumpAttackRecovery(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Idle");
		c->localTimer = F(e)->jumpAttackRecovery;
		setTarget(e, s, NULL);
		break;
	case STEP_TICK: {
		Player* closest = NULL;
		float best = FLT_MAX;
		for (int k = 0; k < s->playerCount; k++) {
			Vec3 d = { s->players[k]->c.obj.pos.x - pos(e).x, s->players[k]->c.obj.pos.y - pos(e).y,
			           s->players[k]->c.obj.pos.z - pos(e).z };
			float n = d.x * d.x + d.y * d.y + d.z * d.z;
			if (n < best) {
				best = n;
				closest = s->players[k];
			}
		}
		if (closest)
			charFaceObject(c, &closest->c.obj);
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	}
}

static void mm3StateJumpAdjustToGrab(Enemy* e, Scene* s, int step, float dt)
{
	MouserModel3State* m = MM3(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		m->jumpDelayTimer = 0;
		m->isJumpAttack = false;
		m->jumpCount = 0;
		m->currentVerticalJumpSpeed = 100;
		if (e->target) {
			float dy = (float)signi(e->target->c.obj.pos.y - pos(e).y);
			setSeekDestination(e, true, pos(e).x, pos(e).y + dy);
			charTurnToFace(C(e), &e->target->c.obj);
		}
		break;
	case STEP_TICK: {
		float mx, my;
		mm3HandleSeekMovement(e, s, dt, &mx, &my);
		if (animIs(e, getIdleAnim(C(e))) && m->jumpDelayTimer == F(e)->jumpDelay)
			changeState(e, s, MM3_GRAB_ANTIC);
		break;
	}
	case STEP_DESTRUCTOR:
		m->jumpCount = 0;
		break;
	}
}

// MouserModel3's states and its overrides of EnemySpawn's (true: handled)
static bool mm3RunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	MouserModel3State* m = MM3(e);
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK) {
			if (!e->slot)
				checkCombatRingSlot(e, s, dt);
			if (isReadyToAttack(e) && c->passiveSpeed.x == 0 && c->passiveSpeed.y == 0 && c->passiveSpeed.z == 0 &&
			    mm3TryGrab(e, s))
				return true;
			if (e->slot)
				changeState(e, s, ENEMY_SEEKING);
		}
		return false; // (then EnemySpawn's, whatever happened)
	case ENEMY_SEEKING:
		if (step == STEP_CONSTRUCTOR || step == STEP_DESTRUCTOR) {
			m->isJumpAttack = false;
			m->currentVerticalJumpSpeed = F(e)->jumpVerticalSpeed;
			if (step == STEP_CONSTRUCTOR && m->hasBeenFullyVisible)
				c->collisionMask |= COL_CAMERA;
			else if (step == STEP_DESTRUCTOR && !gSurvival)
				c->collisionMask &= (uint16_t)~COL_CAMERA;
		}
		return false;
	case ENEMY_ATTACK_DEFAULT: // (after EnemySpawn's): the jump attack
		stateAttackDefault(e, s, step, dt);
		switch (step) {
		case STEP_CONSTRUCTOR:
			charResetSpeed(c);
			MM3(e)->trailActive = true; // (_trail.Start: its two colors)
			charStartTintedFlash(c, &kMM3JumpAttackFlash, FLASH_LOOP);
			charStartShake(c, F(e)->jumpAttackApexDelay, F(e)->jumpAttackApexShakeFrequency, F(e)->jumpAttackApexShakeAmplitude);
			c->localTimer = F(e)->jumpAttackApexDelay;
			c->hasAttackLoopTimer = false;
			c->hasArmor = true;
			break;
		case STEP_TICK:
			if (c->localTimer > 0) {
				c->localTimer -= dt;
				if (c->localTimer <= 0) {
					c->speed = (Vec3){ 0, 0, -F(e)->jumpAttackFallSpeed };
					c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
					c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
					flashStop(&c->flash);
				}
			}
			if (isOnGround(e)) {
				if (!animIs(e, "Pounceland")) {
					c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
					play(e, "Pounceland");
					MM3(e)->trailExtraTimer = 0.1f; // (its trail a little longer, then stopped)
					MM3(e)->trailActive = false;
					flashStop(&c->flash);
					FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y - 0.1f, pos(e).z });
					if (fx) {
						fxPlay(fx, "SpecialdivekickGroundimpact");
						fx->obj.flipped = c->obj.flipped;
					}
					c->hasArmor = false;
				} else if (c->anim.finished) {
					changeState(e, s, MM3_JUMP_ATTACK_RECOVERY);
				}
			}
			break;
		case STEP_DESTRUCTOR:
			MM3(e)->trailActive = false;
			flashStop(&c->flash);
			e->attackCooldownTimer = 0; // (SetAttackCooldown(0))
			c->hasArmor = false;
			break;
		}
		return true;
	case MM3_GRAB_ANTIC:             mm3StateGrabAntic(e, s, step, dt); return true;
	case MM3_GRAB_ANTIC_RECOVERY:    mm3StateGrabAnticRecovery(e, s, step, dt); return true;
	case MM3_GRAB:                   mm3StateGrab(e, s, step, dt); return true;
	case MM3_GRAB_END:               mm3StateGrabEnd(e, s, step, dt); return true;
	case MM3_JUMP_ATTACK_RECOVERY:   mm3StateJumpAttackRecovery(e, s, step, dt); return true;
	case MM3_JUMP_ADJUST_TO_GRAB:    mm3StateJumpAdjustToGrab(e, s, step, dt); return true;
	}
	return false;
}

// Character.Tick's Trail.Tick (not while frozen): following its animator while on (and its extra time), every 0.05 s an
// item (an empty one when not following: the trail fades out)
static void mm3TrailTick(Enemy* e, float dt)
{
	MouserModel3State* m = MM3(e);
	if (m->trailExtraTimer > 0)
		m->trailExtraTimer -= dt;
	bool following = m->trailActive || m->trailExtraTimer > 0;
	if (m->trailTimer > 0) {
		m->trailTimer -= dt;
		return;
	}
	m->trailTimer = 0.05f;
	int slot;
	if (m->trailCount < 2) {
		slot = (m->trailFirst + m->trailCount++) % 2;
	} else {
		slot = m->trailFirst;
		m->trailFirst = (m->trailFirst + 1) % 2;
	}
	memset(&m->trailItems[slot], 0, sizeof(m->trailItems[slot]));
	if (following) {
		const Character* c = &e->c;
		m->trailItems[slot].visible = c->anim.visible;
		m->trailItems[slot].x = c->obj.pos.x + c->animOffset.x;
		m->trailItems[slot].y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
		m->trailItems[slot].frame = animatorFrame(&c->anim);
		m->trailItems[slot].flipped = c->obj.flipped;
	}
}

// Its trail's afterimages to draw (oldest first): IndexedTintedFlashMotionTrailFilter's colors, JumpAttackTrailColor2
// (red) for the older, JumpAttackTrailColor1 (dark red) for the newer
int enemyMouserModel3TrailGhosts(const Enemy* e, PlayerTrailGhost* out, int max)
{
	if (!isMouserModel3(e) || !e->mm3)
		return 0;
	const MouserModel3State* m = e->mm3;
	int count = 0, n = 0;
	for (int i = 0; i < m->trailCount; i++)
		count += m->trailItems[(m->trailFirst + i) % 2].visible;
	static const uint8_t colors[2][4] = { { 139, 0, 0, 255 }, { 255, 0, 0, 255 } }; // (Color.DarkRed, Color.Red)
	for (int i = 0, k = 0; i < m->trailCount && n < max; i++) {
		const __typeof__(m->trailItems[0])* it = &m->trailItems[(m->trailFirst + i) % 2];
		if (!it->visible)
			continue;
		int idx = (int)((float)k / (float)count * 2.0f);
		idx = 1 - (idx < 0 ? 0 : idx > 1 ? 1 : idx);
		out[n++] = (PlayerTrailGhost){ it->frame, it->x, it->y, it->flipped,
		                               { colors[idx][0], colors[idx][1], colors[idx][2], colors[idx][3] } };
		k++;
	}
	return n;
}

// MouserModel3.Reset (after the rest)
static void mm3Reset(Enemy* e)
{
	MouserModel3State* m = MM3(e);
	m->trailActive = false; // (Trail.Reset)
	m->trailExtraTimer = m->trailTimer = 0;
	m->trailCount = m->trailFirst = 0;
	e->hasQuickMeleeReach = false; // (_quickMeleeReach = null)
	mm3ArmsReset(e);
	m->armsState = MM3_ARMS_INACTIVE;
	m->armsLength = 0;
	m->jumpCount = 0;
	m->hasBeenFullyVisible = false;
	m->hasGrabbedPlayer = false;
	m->hasThrownPlayer = false;
	e->shouldTryToAttackAtSeekDestination = false;
	mm3UpdateArmBoxes(e);
}

// MouserModel3.Tick's part (after the rest): its arms
static void mm3Tick(Enemy* e, float dt)
{
	if (e->c.obj.active) // (its arms are active with it)
		animatorTick(&MM3(e)->arms, dt);
	if (!charIsFrozen(&e->c))
		mm3TrailTick(e, dt);
}

// MouserModel3.PostTick's part: once it's been fully on screen, it stays in the camera's bounds while seeking
static void mm3PostTick(Enemy* e, Scene* s)
{
	if (!MM3(e)->hasBeenFullyVisible)
		MM3(e)->hasBeenFullyVisible = isFullyOnScreen(e, s);
}
