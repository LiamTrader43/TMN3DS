// Tenderizer (a BossHenchman): the Foot's armored truck on the autoscroll stage. It drives up and down the right of
// the screen with its gunner (the passenger animator on the same set) shooting, throwing dynamite or rolling the
// truck over the screen; the mid-stage version drives in, throws its dynamite and drives off. It never turns around.
// Included at the end of enemy.c, after boss.inl.

enum {
	TENDERIZER_MOVE_TO_POSITION = 28, TENDERIZER_OUT_OF_CONTROL, TENDERIZER_MACHINE_GUN, TENDERIZER_DYNAMITE,
	TENDERIZER_PRE_ROLL_OVER, TENDERIZER_ROLL_OVER, TENDERIZER_MID_CUTSCENE_START, TENDERIZER_MID_CUTSCENE_END,
};
enum { TENDERIZER_ACTION_OUT_OF_CONTROL = 4, TENDERIZER_ACTION_MACHINE_GUN, TENDERIZER_ACTION_DYNAMITE,
       TENDERIZER_ACTION_ROLL_OVER };
#define BOSS_DEATH_FLY_OFF 4 // (Tenderizer's own death state)
#define TENDERIZER_ROAM_POSITION_COUNT 4
#define TENDERIZER_OUT_OF_CONTROL_POSITION_COUNT 5
#define TENDERIZER_PI 3.14159265358979323846

static bool isTenderizer(const Enemy* e) { return e->boss && e->boss->isTenderizer; }

// Its WarningIcon (drawing only): PlayRight, shown, from its start
static void tenderizerWarningShow(Enemy* e)
{
	if (!e->warning.set)
		return;
	int i = animFind(e->warning.set, "Right");
	if (i < 0)
		return;
	animatorSetAnim(&e->warning, i);
	animatorReplay(&e->warning);
	e->warning.playSpeed = 1;
	e->warning.visible = true;
}

// ...ticked in the intro, hidden once it's done
static void tenderizerWarningTick(Enemy* e, float dt)
{
	if (!e->warning.set)
		return;
	animatorTick(&e->warning, dt);
	if (e->warning.finished)
		e->warning.visible = false;
}

// ParisMath.Lerp (in doubles)
static float tLerpd(double from, double to, double step) { return (float)((to - from) * step + from); }
static float tClamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// Easing.Sine
static float sineEaseOut(double s) { return (float)sin(s * 1.5707963705062866); }
static float sineEaseIn(double s) { return (float)sin(s * 1.5707963705062866 - 1.5707963705062866) + 1.0f; }

static void attackPos(const float* p, float* x, float* y) { *x = p[0], *y = p[1]; }

// GetTenderizerRoamPosition
static void roamPosition(const Enemy* e, int index, float* x, float* y)
{
	const LvlBoss* d = BD(e);
	const float* tr = d->attackPositionTopRight, *br = d->attackPositionBottomRight;
	index = ((index % TENDERIZER_ROAM_POSITION_COUNT) + TENDERIZER_ROAM_POSITION_COUNT) % TENDERIZER_ROAM_POSITION_COUNT;
	switch (index) {
	case 1:  *x = br[0] * 0.6f + tr[0] * 0.4f, *y = br[1] * 0.6f + tr[1] * 0.4f; break;
	case 2:  *x = tr[0] * 0.6f + br[0] * 0.4f, *y = tr[1] * 0.6f + br[1] * 0.4f; break;
	case 3:  attackPos(br, x, y); break;
	default: attackPos(tr, x, y); break;
	}
}

static int closestRoamIndex(const Enemy* e)
{
	int result = 0;
	float best = -1;
	for (int i = 0; i < TENDERIZER_ROAM_POSITION_COUNT; i++) {
		float x, y;
		roamPosition(e, i, &x, &y);
		float d = dist2(x, y, pos(e).x, pos(e).y);
		if (best < 0 || d < best) {
			result = i;
			best = d;
		}
	}
	return result;
}

// GetOutOfControlPosition: back and forth across the middle of its lane (0, 4, 1, 3, 2...)
static void outOfControlPosition(const Enemy* e, int index, float* x, float* y)
{
	const float* tr = BD(e)->attackPositionTopRight, *br = BD(e)->attackPositionBottomRight;
	index = ((index % TENDERIZER_OUT_OF_CONTROL_POSITION_COUNT) + TENDERIZER_OUT_OF_CONTROL_POSITION_COUNT) %
	        TENDERIZER_OUT_OF_CONTROL_POSITION_COUNT;
	index = index % 2 == 0 ? index / 2 : 4 - index / 2;
	float fx = tLerpd(tr[0], br[0], 0.3), fy = tLerpd(tr[1], br[1], 0.3);
	float tx = tLerpd(br[0], tr[0], 0.3), ty = tLerpd(br[1], tr[1], 0.3);
	float k = tClamp01((float)index / 5.0f);
	*x = tLerpd(fx, tx, k);
	*y = tLerpd(fy, ty, k);
}

// The truck's own animation while it drives: up, down or along, played backwards when it backs off (the game's
// PlayReversed can't undo itself on the same animation)
static void updateMovementAnimation(Enemy* e)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	float vx = c->maxSpeed.x, vy = c->maxSpeed.y;
	const char* name = vy < -15.0f ? d->tenderizerMoveUpwardAnim : vy > 15.0f ? d->tenderizerMoveDownwardAnim : d->tenderizerMoveForwardAnim;
	int id = animFind(c->anim.set, name);
	bool forward = vx > 0;
	Animator* a = &c->anim;
	if (a->anim != id || (vx != 0 && a->reversed != forward)) {
		int count = a->set->anims[a->anim].frameCount;
		int frame = a->reversed ? count - 1 - a->frame : a->frame;
		float delay = a->delay;
		animatorSetAnim(a, id);
		animatorReplay(a);
		if (a->reversed != forward)
			animatorPlayReversed(a);
		animatorSetFrame(a, frame);
		a->delay = delay;
	}
}

// MoveToward: heading for a point (and remembering the way, for CheckMoveDestinationReached)
static void moveToward(Enemy* e, float x, float y, float speed, float accel, bool flipToMovement)
{
	struct BossState* b = B(e);
	b->moveStart[0] = pos(e).x, b->moveStart[1] = pos(e).y;
	b->moveEnd[0] = x, b->moveEnd[1] = y;
	float dx = x - pos(e).x, dy = y - pos(e).y;
	normalize(&dx, &dy);
	b->moveDir[0] = dx, b->moveDir[1] = dy;
	moveInDirection(e, dx, dy, speed, accel, flipToMovement);
}

// ParisMath.RatioOnPath
static float ratioOnPath(const float* start, const float* end, float px, float py)
{
	float vx = px - start[0], vy = py - start[1];
	float ex = end[0] - start[0], ey = end[1] - start[1];
	float nx = ex, ny = ey;
	float inv = 1.0f / (float)sqrt((double)(nx * nx + ny * ny)); // (Vector2.Normalize)
	nx *= inv, ny *= inv;
	float len = (float)sqrt((double)(ex * ex + ey * ey));
	if (len == 0)
		return 1;
	float dot = nx * vx + ny * vy;
	if (dot < 0)
		return -1;
	if (dot > len)
		return 1;
	float wx = nx * dot, wy = ny * dot;
	return (float)sqrt((double)(wx * wx + wy * wy)) / len;
}

static bool checkMoveDestinationReached(const Enemy* e)
{
	const struct BossState* b = e->boss;
	float d = dist2(pos(e).x, pos(e).y, b->moveEnd[0], b->moveEnd[1]);
	return d <= 25 || ratioOnPath(b->moveStart, b->moveEnd, pos(e).x, pos(e).y) >= 1;
}

static void startMoveToPosition(Enemy* e, Scene* s, uint8_t nextAction, float x, float y)
{
	struct BossState* b = B(e);
	moveToward(e, x, y, e->c.cls->walkSpeed, e->c.cls->walkAcceleration, true);
	b->moveNextAction = nextAction;
	changeState(e, s, TENDERIZER_MOVE_TO_POSITION);
}

static void doneMoveToPosition(Enemy* e, Scene* s)
{
	switch (B(e)->moveNextAction) {
	case ACTION_STANDARD_ATTACK:           changeState(e, s, HENCH_STANDARD_ATTACK); break;
	case TENDERIZER_ACTION_MACHINE_GUN:    changeState(e, s, TENDERIZER_MACHINE_GUN); break;
	case TENDERIZER_ACTION_ROLL_OVER:      changeState(e, s, TENDERIZER_PRE_ROLL_OVER); break;
	case TENDERIZER_ACTION_DYNAMITE:       changeState(e, s, TENDERIZER_DYNAMITE); break;
	default:                               changeState(e, s, HENCH_ROAMING); break;
	}
}

// GenerateDynamitePositions: three spots down its lane, shuffled
static void generateDynamitePositions(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const float* tr = BD(e)->attackPositionTopRight, *br = BD(e)->attackPositionBottomRight;
	static const float k[3] = { 0.25f, 0.5f, 0.75f };
	float pts[3][2];
	for (int i = 0; i < 3; i++) {
		pts[i][0] = tr[0] * k[i] + br[0] * (1.0f - k[i]);
		pts[i][1] = tr[1] * k[i] + br[1] * (1.0f - k[i]);
	}
	int order[3] = { 0, 1, 2 };
	shuffleInts(s, "Helpers.Shuffle", order, 3);
	for (int i = 0; i < 3; i++)
		b->dynamitePositions[i][0] = pts[order[i]][0], b->dynamitePositions[i][1] = pts[order[i]][1];
	b->dynamitePositionCount = 3;
}

// Tenderizer.StartAction (false: BossHenchman's)
static bool tenderizerStartAction(Enemy* e, Scene* s, uint8_t action)
{
	struct BossState* b = B(e);
	const float* tr = BD(e)->attackPositionTopRight, *br = BD(e)->attackPositionBottomRight;
	switch (action) {
	case TENDERIZER_ACTION_OUT_OF_CONTROL:
		changeState(e, s, TENDERIZER_OUT_OF_CONTROL);
		return true;
	case TENDERIZER_ACTION_MACHINE_GUN: {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		const float* t = pos(e).y < cy ? tr : br;
		startMoveToPosition(e, s, TENDERIZER_ACTION_MACHINE_GUN, t[0], t[1]);
		return true;
	}
	case TENDERIZER_ACTION_DYNAMITE:
		generateDynamitePositions(e, s);
		b->dynamiteCounter = 0;
		startMoveToPosition(e, s, TENDERIZER_ACTION_DYNAMITE, b->dynamitePositions[0][0], b->dynamitePositions[0][1]);
		return true;
	case TENDERIZER_ACTION_ROLL_OVER:
		startMoveToPosition(e, s, TENDERIZER_ACTION_ROLL_OVER, (tr[0] + br[0]) / 2.0f, (tr[1] + br[1]) / 2.0f);
		return true;
	case ACTION_STANDARD_ATTACK:
		if (e->target)
			startMoveToPosition(e, s, ACTION_STANDARD_ATTACK, pos(e).x, e->target->c.obj.pos.y);
		return true;
	case ACTION_CHARGE:
		return true;
	default:
		return false;
	}
}

// Tenderizer.SelectSpecial: the machine gun or the dynamite
static void tenderizerSelectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	double r = sceneRandomDouble(s, "Tenderizer.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	b->specialCurrent = r < (double)k ? TENDERIZER_ACTION_MACHINE_GUN : TENDERIZER_ACTION_DYNAMITE;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates)
		b->specialCurrent = b->specialCurrent == TENDERIZER_ACTION_DYNAMITE ? TENDERIZER_ACTION_MACHINE_GUN : TENDERIZER_ACTION_DYNAMITE;
}

// ---- The passenger (its gunner) ----

// Tenderizer.GetAttackAnimator: its gunner's attacks play on the passenger
static Animator* tenderizerAttackAnimator(Enemy* e, const AttackStats* a)
{
	struct BossState* b = B(e);
	if (a && (a == b->standardAttack || a == b->machineGunAttack || a == b->dynamiteAttack))
		return &b->passenger;
	return &e->c.anim;
}

static void passengerPlay(Enemy* e, const char* name)
{
	Animator* p = &B(e)->passenger;
	animatorSetAnim(p, animFind(p->set, name)); // (CurrentAnimationID's setter)
}

static bool passengerIs(const Enemy* e, const char* name)
{
	const Animator* p = &e->boss->passenger;
	return p->anim == animFind(p->set, name);
}

// GetProjectileSpawnPosition for the gunner's shots: its first anchor (where its drawing put it), a little in front
static Vec3 passengerSpawnPosition(const Enemy* e)
{
	const struct BossState* b = e->boss;
	const Animator* p = &b->passenger;
	const TanmFrame* f = &p->set->frames[animatorFrame(p)];
	float vx, vy;
	if (f->anchorCount > 0) {
		const TanmAnchor* an = &p->set->anchors[f->anchorFirst];
		vx = (float)an->x + e->c.boxAnimPos[0]; // (TransformPoint: unflipped, at the passenger's position)
		vy = (float)an->y + e->c.boxAnimPos[1] + pos(e).z;
	} else {
		vx = pos(e).x;
		vy = pos(e).y - (float)f->rectH;
	}
	float n = pos(e).y + 16.0f;
	return (Vec3){ vx, n, pos(e).z - (vy - n) };
}

static void startOutOfControl(Enemy* e);

// Tenderizer.PassengerAnimationMessageReceived
static void passengerEvent(void* ctx, const Animator* a, const char* event)
{
	(void)a;
	Enemy* e = ctx;
	Scene* s = e->c.scene;
	struct BossState* b = B(e);
	if (!strcmp(event, "Shoot")) {
		const AttackStats* cur = e->c.currentAttack;
		if (cur && cur->projectileAttack >= 0)
			tenderizerShoot(e, s, attackAt(s->attacks, cur->projectileAttack));
	} else if (!strcmp(event, "OutOfControl")) {
		if (!b->outOfControlActive)
			startOutOfControl(e);
	} else if (!strcmp(event, "StartRollOver")) {
		if (e->c.state != BOSS_INTRO)
			changeState(e, s, TENDERIZER_ROLL_OVER);
	}
}

// ShootProjectileAttack: the dynamite is lobbed at its target (or roughly back the way it came), allowing for the
// scroll; the machine gun shoots straight back
static void tenderizerShoot(Enemy* e, Scene* s, const AttackStats* pa)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (!pa)
		return;
	if (b->dynamiteAttack && pa == attackAt(s->attacks, b->dynamiteAttack->projectileAttack)) {
		Vec3 sp = passengerSpawnPosition(e);
		float vx, vy;
		if (e->target) {
			vx = e->target->c.obj.pos.x, vy = e->target->c.obj.pos.y;
		} else {
			float r1 = (float)sceneRandomDouble(s, "Tenderizer.ShootProjectileAttack");
			bool pos1 = !(sceneRandomDouble(s, "Tenderizer.ShootProjectileAttack") < 0.5);
			float a = r1 * (float)TENDERIZER_PI / 8.0f * (float)(pos1 ? 1 : -1) + (float)TENDERIZER_PI;
			float dx = (float)cos((double)a), dy = (float)sin((double)a);
			if (fabsf(dx) < 1e-07f)
				dx = 0;
			if (fabsf(dy) < 1e-07f)
				dy = 0;
			vx = sp.x + dx * 250.0f, vy = sp.y + dy * 250.0f;
		}
		vx -= sp.x, vy -= sp.y;
		float nx = vx, ny = vy;
		if (nx != 0 || ny != 0)
			normalize(&nx, &ny);
		AutoScroll* as = sceneAutoScroll(s);
		if (as && as->data->canApplyPassiveSpeed) {
			Vec3 es = autoScrollEffectiveSpeed(as, gSettings.autoScrollAirHazardSpeedFactor);
			vx -= es.x, vy -= es.y;
		}
		Vec3 accel = { pa->projAcceleration[0], pa->projAcceleration[1], pa->projAcceleration[2] };
		Vec3 speed = { vx + 60.0f * nx, vy + 60.0f * ny, pa->projSpeed[2] * 1.0f };
		Vec3 maxSpeed = { 0, 0, pa->projMaxSpeed[2] };
		projectileSpawnEx(s, &c->obj, pa, sp, accel, speed, maxSpeed);
		return;
	}
	Vec3 sp = (b->machineGunAttack && pa == attackAt(s->attacks, b->machineGunAttack->projectileAttack)) ? passengerSpawnPosition(e)
	                                                                                                   : charProjectileSpawnPosition(c);
	projectileSpawn(s, &c->obj, pa, sp, (Vec3){ -1, 0, 0 });
}

// ---- Out of control ----

static void startOutOfControl(Enemy* e)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	animatorSetAnim(&c->anim, animFind(c->anim.set, BD(e)->tenderizerOutOfControlAnim));
	b->roamReverse = !b->roamReverse;
	b->outOfControlStepCounter = 0;
	b->outControlPositionIndex = 0;
	b->outOfControlActive = true;
	b->outOfControlDecelerating = false;
	float x, y;
	outOfControlPosition(e, b->outControlPositionIndex, &x, &y);
	moveToward(e, x, y, BD(e)->outOfControlSpeedMax, BD(e)->outOfControlFirstAcceleration, true);
}

static void outOfControlMoveToward(Enemy* e)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	float x, y;
	outOfControlPosition(e, b->outControlPositionIndex, &x, &y);
	moveToward(e, x, y, b->outOfControlDecelerating ? 0.0f : d->outOfControlSpeedMax,
	           b->outOfControlDecelerating ? d->outOfControlDeceleration : d->outOfControlAcceleration, true);
}

static void updateOutOfControl(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (checkMoveDestinationReached(e)) {
		if ((c->maxSpeed.x != 0 || c->speed.x != 0) && fabsf(pos(e).x - b->moveEnd[0]) < 16) {
			c->obj.pos.x = b->moveEnd[0];
			sceneInvalidate(s, &c->obj);
			c->maxSpeed.x = 0;
			c->speed.x = 0;
		}
		b->outControlPositionIndex += b->roamReverse ? -1 : 1;
		outOfControlMoveToward(e);
		b->outOfControlStepCounter++;
	}
	if (b->outOfControlStepCounter >= BD(e)->outOfControlStepCount && !b->outOfControlDecelerating) {
		b->outOfControlDecelerating = true; // StartOutOfControlDecelerating
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
	}
	if (b->outOfControlDecelerating && c->speed.x == 0 && c->speed.y == 0)
		b->outOfControlActive = false;
}

// ---- States ----

bool enemyIsCutsceneController(const Enemy* e) { return isTenderizer(e); }
bool enemyIsPlayingCutscene(const Enemy* e) { return isTenderizer(e) && e->c.state == BOSS_INTRO; }
bool enemyCanSendCutsceneLock(const Enemy* e) { return isTenderizer(e) && !BD(e)->isMidCutscene; }

// Tenderizer.StateIntro: it drives in from the right (the mid-stage one is already placed), its gunner taunts until
// the boss banner is done
static void tenderizerStateIntro(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		c->localTimer = 0;
		b->tempLoopCount = 0;
		b->introStarted = false;
		c->minHP = c->maxHP;
		if (!d->isMidCutscene) {
			b->tempPositionStart = (Vec3){ pos(e).x + (float)CAMERA_FRAME_W, pos(e).y, pos(e).z };
			b->tempPositionEnd = pos(e);
			c->obj.pos = b->tempPositionStart;
			sceneInvalidate(s, &c->obj);
			b->fadeBGTimer = 0.5f;
		}
		break;
	case STEP_TICK: {
		if (!b->introStarted) {
			updateMovementAnimation(e);
			animatorStop(&b->passenger);
			tenderizerWarningShow(e); // (_warning.PlayRight: the right edge's warning as it drives in)
			sceneBroadcast(s, &c->obj, MSG_CUTSCENE_LOCK, NULL); // (message 14)
			b->introStarted = true;
			if (!d->isMidCutscene && gAudioHooks)
				gAudioHooks->playMusic("BOSS_Main_Loop_A", "BOSS_Main_Intro", true, true, 1);
		}
		if (b->fadeBGTimer > 0) { // the backdrop darkens (BackgroundAmbientColor: drawing only)
			b->fadeBGTimer -= dt;
			float t = tClamp01(1.0f - b->fadeBGTimer / 0.5f);
			s->backgroundAmbient[0] = s->backgroundAmbient[1] = s->backgroundAmbient[2] = 0;
			s->backgroundAmbient[3] = (uint8_t)(156.0f * t + 0.5f); // (Color.Lerp from transparent to (0,0,0,156))
		}
		c->localTimer += dt;
		tenderizerWarningTick(e, dt);
		float n = sineEaseOut((double)tClamp01((c->localTimer - 1.5f) / 2.0f));
		float k = 0.3f;
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = s->players[i];
			if (p->c.obj.pos.x >= s->camera->x + (float)CAMERA_FRAME_W / 2.0f - (float)CAMERA_FRAME_W / 4.0f)
				p->c.passiveSpeed = (Vec3){ tClamp01(c->localTimer / k) * -500.0f, 0, 0 };
		}
		Vec3 a = b->tempPositionStart, t = b->tempPositionEnd;
		c->obj.pos = (Vec3){ tLerpd(a.x, t.x, n), tLerpd(a.y, t.y, n), tLerpd(a.z, t.z, n) };
		sceneInvalidate(s, &c->obj);
		scenePlaySound(s, d->rollSound);
		updateMovementAnimation(e);
		if (n >= 1) {
			c->anim.playSpeed = 1;
			if (!b->passenger.visible)
				passengerPlay(e, d->passengerRollOverTauntAnticAnim);
			SceneObject* banner = sceneFindByName(s, "CutsceneBossBanner");
			bool bannerDone = !banner || (banner->active && banner->kind == OBJ_CUTSCENE && ((CutscenePlayer*)banner)->state == 2);
			if (bannerDone) {
				changeState(e, s, ENEMY_IDLE); // OnIntroDone
				changePattern(e, PATTERN_ROAM);
			} else if (b->passenger.finished) {
				if (passengerIs(e, d->passengerRollOverTauntAnticAnim)) {
					passengerPlay(e, d->passengerRollOverTauntActiveAnim);
				} else if (passengerIs(e, d->passengerRollOverTauntActiveAnim)) {
					if (++b->tempLoopCount >= d->passengerRollOverTauntActiveLoopCount)
						passengerPlay(e, d->passengerRollOverTauntEndAnim);
				} else if (passengerIs(e, d->passengerRollOverTauntEndAnim)) {
					if (d->isMidCutscene) {
						changeState(e, s, ENEMY_IDLE);
						changePattern(e, PATTERN_ROAM);
					} else if (banner && !banner->active) {
						sceneSetActive(s, banner, true);
						if (banner->kind == OBJ_CUTSCENE)
							cutscenePlayerStart((CutscenePlayer*)banner);
					}
				}
			}
		} else {
			c->anim.playSpeed = 2;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->minHP = 0;
		sceneBroadcast(s, &c->obj, MSG_CUTSCENE_UNLOCK, NULL); // (message 15)
		e->warning.visible = false;
		animatorStop(&b->passenger);
		stopIntro(e, s);
		e->c.canBeHurt = true;
		break;
	}
}

static void tenderizerStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		b->roamReverse = sceneRandomDouble(s, "Tenderizer.StateRoaming") < 0.5;
		b->roamIndex = closestRoamIndex(e);
		float x, y;
		roamPosition(e, b->roamIndex, &x, &y);
		moveToward(e, x, y, c->cls->walkSpeed, c->cls->walkAcceleration, true);
		break;
	}
	case STEP_TICK:
		updateMovementAnimation(e);
		scenePlaySound(s, BD(e)->rollSound);
		if (isRoamTimedOut(e) && b->currentPattern == PATTERN_ROAM)
			changePattern(e, PATTERN_SPECIAL_ATTACK);
		// (UpdateTeamUp: no partner)
		if (bossTryStartAttack(e)) {
			bossSelectAttack(e, s);
		} else if (checkMoveDestinationReached(e)) {
			b->roamIndex += b->roamReverse ? -1 : 1;
			float x, y;
			roamPosition(e, b->roamIndex, &x, &y);
			moveToward(e, x, y, c->cls->walkSpeed, c->cls->walkAcceleration, true);
		}
		break;
	}
}

static void tenderizerStateMoveToPosition(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		moveInDirection(e, b->moveDir[0], b->moveDir[1], c->cls->runSpeed, c->cls->runAcceleration, true);
		c->accel.z = charGravityAccel(c);
		c->maxSpeed.z = charGravityMax(c);
		break;
	case STEP_TICK: {
		updateMovementAnimation(e);
		scenePlaySound(s, BD(e)->rollSound);
		Vec3 pc = c->col.correction, m = c->maxSpeed;
		if (checkMoveDestinationReached(e)) {
			float k = BD(e)->brakeDeceleration;
			c->accel = (Vec3){ k, k, charGravityAccel(c) };
			doneMoveToPosition(e, s);
		} else if ((m.x == 0 && m.y == 0) || (pc.x != 0 && m.x != 0 && signf(pc.x) == -signf(m.x)) ||
		           (pc.y != 0 && m.y != 0 && signf(pc.y) == -signf(m.y))) {
			doneMoveToPosition(e, s);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		break;
	}
}

static void tenderizerStateStandardAttack(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->standardAttack->animLoop);
		c->accel = (Vec3){ BD(e)->brakeDeceleration, BD(e)->brakeDeceleration, c->accel.z };
		break;
	case STEP_TICK:
		scenePlaySound(s, BD(e)->rollSound);
		if (b->outOfControlActive)
			updateOutOfControl(e, s);
		else
			updateMovementAnimation(e);
		break;
	case STEP_DESTRUCTOR:
		if (c->nextState != TENDERIZER_OUT_OF_CONTROL)
			animatorStop(&b->passenger);
		break;
	}
	henchStateStandardAttack(e, s, step, dt);
}

static void tenderizerStateOutOfControl(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		passengerPlay(e, d->passengerOutOfControlAnticAnim);
		break;
	case STEP_TICK:
		if (b->passenger.finished) {
			if (passengerIs(e, d->passengerOutOfControlAnticAnim))
				passengerPlay(e, d->passengerOutOfControlActiveAnim);
			else
				animatorStop(&b->passenger);
		}
		scenePlaySound(s, d->rollSound);
		if (b->outOfControlActive)
			updateOutOfControl(e, s);
		else if (b->outOfControlDecelerating)
			changeState(e, s, ENEMY_IDLE);
		break;
	case STEP_DESTRUCTOR:
		animatorStop(&b->passenger);
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		stopAction(e, s);
		break;
	}
}

static void tenderizerStateMachineGun(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->currentAttack = b->machineGunAttack;
		bossUpdateTarget(e, s);
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = (float)d->machineGunLoopCount * animDurationByName(e, b->machineGunAttack->animLoop);
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		const Player* t = e->target;
		float dirY;
		if (t && t->c.obj.pos.y > d->attackPositionTopRight[1] && t->c.obj.pos.y < d->attackPositionBottomRight[1])
			dirY = pos(e).y < t->c.obj.pos.y ? 1.0f : -1.0f;
		else
			dirY = pos(e).y < cy ? 1.0f : -1.0f;
		moveInDirection(e, 0, dirY, d->machineGunMoveSpeed, d->machineGunMoveAccel, true);
		break;
	}
	case STEP_TICK:
		if ((pos(e).y < d->attackPositionTopRight[1] && c->maxSpeed.y < 0) ||
		    (pos(e).y > d->attackPositionBottomRight[1] && c->maxSpeed.y > 0))
			c->maxSpeed = (Vec3){ c->maxSpeed.x * -0.0f, c->maxSpeed.y * -1.0f, c->maxSpeed.z * -0.0f };
		updateMovementAnimation(e);
		scenePlaySound(s, d->rollSound);
		break;
	case STEP_DESTRUCTOR:
		animatorStop(&b->passenger);
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void tenderizerStateDynamite(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->dynamiteAttack;
		c->accel = (Vec3){ BD(e)->brakeDeceleration, BD(e)->brakeDeceleration, c->accel.z };
		bossUpdateTarget(e, s);
		break;
	case STEP_TICK:
		updateMovementAnimation(e);
		scenePlaySound(s, BD(e)->rollSound);
		break;
	case STEP_DESTRUCTOR:
		animatorStop(&b->passenger);
		break;
	}
	baseStateAttack(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR)
		animatorReplay(&b->passenger);
}

static void tenderizerStatePreRollOver(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		passengerPlay(e, d->passengerRollOverTauntAnticAnim);
		b->tempLoopCount = 0;
		c->localTimer++;
		break;
	case STEP_TICK:
		if (!passengerIs(e, d->passengerRollOverTauntAnticAnim)) {
			// (ParisMath.Vector3FromAngle: the truck shakes about)
			float a = (float)sin((double)(c->localTimer * 30.0f)) * (float)TENDERIZER_PI;
			float ox = (float)cos((double)a), oy = (float)sin((double)a);
			c->animOffset = (Vec3){ fabsf(ox) < 1e-07f ? 0 : ox, fabsf(oy) < 1e-07f ? 0 : oy, 0 };
			c->anim.playSpeed = 2;
		}
		c->localTimer += dt;
		updateMovementAnimation(e);
		scenePlaySound(s, d->rollSound);
		if (!b->passenger.finished)
			break;
		if (passengerIs(e, d->passengerRollOverTauntAnticAnim)) {
			passengerPlay(e, d->passengerRollOverTauntActiveAnim);
		} else if (passengerIs(e, d->passengerRollOverTauntActiveAnim)) {
			if (++b->tempLoopCount >= d->passengerRollOverTauntActiveLoopCount)
				passengerPlay(e, d->passengerRollOverTauntEndAnim);
		}
		break;
	case STEP_DESTRUCTOR:
		c->anim.playSpeed = 1;
		c->animOffset = (Vec3){ 0, 0, 0 };
		animatorStop(&b->passenger);
		break;
	}
}

static void tenderizerStateRollOver(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		bossUpdateTarget(e, s);
		float dx, dy;
		if (e->target) {
			dx = e->target->c.obj.pos.x - pos(e).x, dy = e->target->c.obj.pos.y - pos(e).y;
			if (dx != 0 || dy != 0)
				normalize(&dx, &dy);
		} else {
			float a = (float)(sceneRandomDouble(s, "Tenderizer.StateRollOver") * TENDERIZER_PI * 2.0);
			dx = (float)cos((double)a), dy = (float)sin((double)a);
			if (fabsf(dx) < 1e-07f)
				dx = 0;
			if (fabsf(dy) < 1e-07f)
				dy = 0;
		}
		b->rollOverDirection[0] = dx, b->rollOverDirection[1] = dy;
		moveInDirection(e, dx, dy, d->rollOverSpeedMax, d->rollOverAcceleration, true);
		b->rollOverBounceCount = 0;
		charStartBodyAttack(c, b->rollOverAttack);
		c->collisionMask |= COL_CAMERA;
		c->anim.playSpeed = 2;
		scenePlaySound(s, d->rollOverStartSound);
		break;
	}
	case STEP_TICK: {
		updateMovementAnimation(e);
		scenePlaySound(s, d->rollOverAttackSoundLoop);
		Vec3 pc = c->col.correction;
		if (fabsf(pc.x) < fabsf(c->col.camera.x))
			pc.x = c->col.camera.x;
		if (fabsf(pc.y) < fabsf(c->col.camera.y))
			pc.y = c->col.camera.y;
		if (pc.x != 0 && c->speed.x != 0 && signf(pc.x) == -signf(c->speed.x)) {
			b->rollOverBounceCount++;
			c->speed.x = -c->speed.x;
			c->maxSpeed.x = -c->maxSpeed.x;
			scenePlaySound(s, d->rollOverAttackHitWallSound);
			charStartShake(c, 0.4f, 10.0f, 1.5f);
		}
		if (pc.y != 0 && c->speed.y != 0 && signf(pc.y) == -signf(c->speed.y)) {
			b->rollOverBounceCount++;
			c->speed.y = -c->speed.y;
			c->maxSpeed.y = -c->maxSpeed.y;
			scenePlaySound(s, d->rollOverAttackHitWallSound);
			charStartShake(c, 0.4f, 10.0f, 1.5f);
		}
		if (b->rollOverBounceCount >= d->rollOverBounceCount)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	case STEP_DESTRUCTOR:
		c->anim.playSpeed = 1;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		animatorStop(&b->passenger);
		stopAction(e, s);
		break;
	}
}

// The mid-stage drive-by: in from the right, then its dynamite
static void tenderizerStateMidCutsceneStart(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		b->tempPositionStart = (Vec3){ pos(e).x + (float)CAMERA_FRAME_W * 0.75f, pos(e).y, pos(e).z };
		b->tempPositionEnd = pos(e);
		c->obj.pos = b->tempPositionStart;
		sceneInvalidate(s, &c->obj);
		c->localTimer = 0;
		updateMovementAnimation(e);
		animatorStop(&b->passenger);
		b->introStarted = false;
		c->minHP = c->maxHP;
		break;
	case STEP_TICK: {
		if (!b->introStarted) {
			tenderizerWarningShow(e);
			b->introStarted = true;
		}
		c->localTimer += dt;
		tenderizerWarningTick(e, dt);
		float n = sineEaseOut((double)tClamp01((c->localTimer - 1.5f) / 2.0f));
		Vec3 a = b->tempPositionStart, t = b->tempPositionEnd;
		c->obj.pos = (Vec3){ tLerpd(a.x, t.x, n), tLerpd(a.y, t.y, n), tLerpd(a.z, t.z, n) };
		sceneInvalidate(s, &c->obj);
		scenePlaySound(s, BD(e)->rollSound);
		updateMovementAnimation(e);
		if (n >= 1)
			startAction(e, s, TENDERIZER_ACTION_DYNAMITE);
		else
			c->anim.playSpeed = 2;
		break;
	}
	case STEP_DESTRUCTOR:
		e->warning.visible = false;
		c->anim.playSpeed = 1;
		break;
	}
}

// ...and off to the right again
static void tenderizerStateMidCutsceneEnd(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		charResetSpeed(c);
		b->tempPositionStart = pos(e);
		b->tempPositionEnd = (Vec3){ pos(e).x + (float)CAMERA_FRAME_W * 0.75f, pos(e).y, pos(e).z };
		c->obj.pos = b->tempPositionStart;
		sceneInvalidate(s, &c->obj);
		c->localTimer = 0;
		updateMovementAnimation(e);
		animatorStop(&b->passenger);
		break;
	case STEP_TICK: {
		c->localTimer += dt;
		float n = sineEaseIn((double)tClamp01((c->localTimer - 1.0f) / 2.0f));
		Vec3 a = b->tempPositionStart, t = b->tempPositionEnd;
		c->obj.pos = (Vec3){ tLerpd(a.x, t.x, n), tLerpd(a.y, t.y, n), tLerpd(a.z, t.z, n) };
		sceneInvalidate(s, &c->obj);
		scenePlaySound(s, BD(e)->rollSound);
		updateMovementAnimation(e);
		if (n >= 1)
			enemyDespawn(e, s);
		else
			c->anim.playSpeed = 2;
		break;
	}
	case STEP_DESTRUCTOR:
		c->anim.playSpeed = 1;
		break;
	}
}

// Tenderizer's states over BossHenchman's (false: theirs)
static bool tenderizerRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case BOSS_INTRO:                       tenderizerStateIntro(e, s, step, dt); return true;
	case HENCH_ROAMING:                    tenderizerStateRoaming(e, s, step, dt); return true;
	case HENCH_STANDARD_ATTACK:            tenderizerStateStandardAttack(e, s, step, dt); return true;
	case TENDERIZER_MOVE_TO_POSITION:      tenderizerStateMoveToPosition(e, s, step, dt); return true;
	case TENDERIZER_OUT_OF_CONTROL:        tenderizerStateOutOfControl(e, s, step, dt); return true;
	case TENDERIZER_MACHINE_GUN:           tenderizerStateMachineGun(e, s, step, dt); return true;
	case TENDERIZER_DYNAMITE:              tenderizerStateDynamite(e, s, step, dt); return true;
	case TENDERIZER_PRE_ROLL_OVER:         tenderizerStatePreRollOver(e, s, step, dt); return true;
	case TENDERIZER_ROLL_OVER:             tenderizerStateRollOver(e, s, step, dt); return true;
	case TENDERIZER_MID_CUTSCENE_START:    tenderizerStateMidCutsceneStart(e, s, step, dt); return true;
	case TENDERIZER_MID_CUTSCENE_END:      tenderizerStateMidCutsceneEnd(e, s, step, dt); return true;
	case ENEMY_IDLE:
		bossStateIdle(e, s, step, dt);
		if (step == STEP_TICK)
			scenePlaySound(s, BD(e)->rollSound);
		return true;
	case ENEMY_KNOCKDOWN_FALL:
		bossStateKnockdownFall(e, s, step, dt);
		if (step == STEP_TICK)
			scenePlaySound(s, BD(e)->rollSound);
		return true;
	case ENEMY_KO:
		bossStateKO(e, s, step, dt);
		if (step == STEP_TICK)
			scenePlaySound(s, BD(e)->rollSound); // (and the roll fades out: audio only)
		return true;
	default:
		return false;
	}
}

// Tenderizer.OnAttackEnd: the defense shot goes out of control; each stick of dynamite, the next spot (the mid-stage
// one drives off after its last). False: BossHenchman's.
static bool tenderizerOnAttackEnd(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const AttackStats* cur = e->c.currentAttack;
	if (cur == b->standardAttack) {
		startAction(e, s, TENDERIZER_ACTION_OUT_OF_CONTROL);
		return true;
	}
	if (cur == b->dynamiteAttack) {
		b->dynamiteCounter++;
		if (b->dynamiteCounter < BD(e)->dynamiteProjectileCount && b->dynamitePositionCount > 0) {
			int i = b->dynamiteCounter % b->dynamitePositionCount;
			startMoveToPosition(e, s, TENDERIZER_ACTION_DYNAMITE, b->dynamitePositions[i][0], b->dynamitePositions[i][1]);
			return true;
		}
		stopAction(e, s);
		if (BD(e)->isMidCutscene) {
			changeState(e, s, TENDERIZER_MID_CUTSCENE_END);
			return true;
		}
	}
	return false;
}

// ---- Death ----

static void tenderizerDeathStaggering(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, charJumpGravity(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->speed = (Vec3){ 0, 0, 120 };
		updateMovementAnimation(e);
		c->anim.playSpeed = 3;
		animatorStop(&b->passenger);
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		charStartShake(c, d->bossDeathShakeDuration, d->bossDeathShakeFrequency, d->bossDeathShakeAmplitude);
		b->deathShakeTimer = d->bossDeathShakeDuration;
		charStopBodyAttack(c);
		break;
	case STEP_TICK:
		b->deathShakeTimer -= dt;
		if (b->deathShakeTimer <= 0)
			bossDeathChangeState(e, s, BOSS_DEATH_FLY_OFF);
		break;
	case STEP_DESTRUCTOR:
		charStopShake(c);
		break;
	}
}

static void tenderizerDeathFlyOff(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		SceneObject* o = sceneSpawnByPath(s, BD(e)->tenderizerDeathFXPath, pos(e));
		b->deathFX = o && o->kind == OBJ_PARTICLEFX ? (ParticleFX*)o : NULL;
		if (b->deathFX) {
			particleFXSetLink(b->deathFX, &c->obj);
			b->deathFX->canAutoScroll = false;
		}
		c->localTimer = 0;
		b->deathTimer = 0;
		break;
	}
	case STEP_TICK: {
		float k = 0.3f;
		for (int i = 0; i < s->playerCount; i++) {
			Player* p = s->players[i];
			if (p->c.obj.pos.x >= s->camera->x + (float)CAMERA_FRAME_W / 2.0f - (float)CAMERA_FRAME_W / 4.0f)
				p->c.passiveSpeed = (Vec3){ tClamp01(c->localTimer / k) * -500.0f, 0, 0 };
		}
		if (c->maxSpeed.x == 0) {
			b->deathTimer += dt;
			if (b->deathTimer >= 0.3f) {
				c->maxSpeed = (Vec3){ 120, 0, charGravityMax(c) };
				c->accel = (Vec3){ 60, 0, charGravityAccel(c) };
				b->deathTimer = 0;
			}
		} else if (!c->obj.visibleOnScreen) {
			b->deathTimer += dt;
			if (b->deathTimer >= 1.5f)
				bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		}
		break;
	}
	}
}

static void tenderizerDeathPostWait(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	if (step != STEP_CONSTRUCTOR)
		return;
	if (b->deathFX && b->deathFX->obj.active)
		sceneSetActive(s, &b->deathFX->obj, false);
	b->deathFX = NULL;
	sceneSpawnByPath(s, BD(e)->tenderizerDeathFXPath2,
	                 (Vec3){ s->camera->x + (float)CAMERA_FRAME_W, s->camera->y + pos(e).y, 0 });
	sceneCameraShake(s, 5, 5, 1);
	animatorStop(&c->anim);
	animatorStop(&b->passenger);
	c->shadowVisible = false;
	for (int i = 0; i < 3; i++)
		if (b->dust[i])
			particleFXStopEmitters(b->dust[i]);
}

// Tenderizer's death states over Boss's (false: theirs)
static bool tenderizerDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case BOSS_DEATH_STAGGERING: tenderizerDeathStaggering(e, s, step, dt); return true;
	case BOSS_DEATH_FLY_OFF:    tenderizerDeathFlyOff(e, s, step, dt); return true;
	case BOSS_DEATH_POST_WAIT:  tenderizerDeathPostWait(e, s, step, dt); return true;
	default:                    return false;
	}
}

// ---- Tick, reset and the rest ----

// Tenderizer.Tick (after Boss's and BossHenchman's): its gunner, its three dust trails, the mid-stage drive-by's
// rumbling
static void tenderizerTick(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	animatorTick(&b->passenger, dt);
	if (!b->hasDust) {
		b->hasDust = true;
		const TanmFrame* f = &c->anim.set->frames[animatorFrame(&c->anim)];
		for (int i = 0; i < 3; i++) {
			char name[8] = { 'S', 'p', 'a', 'w', 'n', (char)('1' + i), 0 };
			Vec3 at = { 0, 0, 0 };
			for (uint32_t k = 0; k < f->anchorCount; k++) {
				const TanmAnchor* an = &c->anim.set->anchors[f->anchorFirst + k];
				if (!strcmp(animString(c->anim.set, an->name), name)) { // (To3D: z is minus y; unflipped)
					at = (Vec3){ (float)an->x, 0, -(float)an->y };
					break;
				}
			}
			at.y += 0.1f;
			SceneObject* o = sceneSpawnByPath(s, "FX\\TenderizerDust", (Vec3){ pos(e).x + at.x, pos(e).y + at.y, pos(e).z + at.z });
			ParticleFX* p = o && o->kind == OBJ_PARTICLEFX ? (ParticleFX*)o : NULL;
			if (p) {
				p->linkType = 0;
				p->linkAttachmentOffset = at;
				particleFXSetLink(p, &c->obj);
				particleFXSetFlipped(p, false);
			}
			b->dust[i] = p;
		}
	}
	if (!BD(e)->isMidCutscene || !c->obj.visibleOnScreen)
		return;
	b->midcutsceneTimer += dt;
	if (b->midcutsceneTimer >= 8.4f && b->midcutsceneTimer < 16.4f) {
		b->midcutsceneShakeTimer -= dt;
		if (b->midcutsceneShakeTimer <= 0) {
			float k = b->midcutsceneTimer < 9.4f ? 3.0f : 5.0f;
			sceneCameraShake(s, k, k, 0.1f);
			b->midcutsceneShakeTimer = 0.1f;
		}
	}
}

// Tenderizer.Reset (after BossHenchman's)
static void tenderizerReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (!e->warning.set && enemyWarningSet()) // (its WarningIcon: Init)
		animatorInit(&e->warning, enemyWarningSet());
	if (e->warning.set) { // (_warning.Reset: stopped; hidden)
		animatorReset(&e->warning);
		e->warning.paused = true;
		e->warning.visible = false;
	}
	c->canBeMovedByClientAttack = false;
	animatorReset(&b->passenger);
	animatorStop(&b->passenger);
	b->hasDust = false;
	for (int i = 0; i < 3; i++)
		b->dust[i] = NULL;
	b->roamIndex = 0;
	b->roamReverse = false;
	c->collisionMask &= (uint16_t)~COL_CAMERA;
	b->roamCounterZoneX = 0;
	for (int i = 0; i < TENDERIZER_ROAM_POSITION_COUNT; i++) {
		float x, y;
		roamPosition(e, i, &x, &y);
		if (b->roamCounterZoneX == 0 || x < b->roamCounterZoneX)
			b->roamCounterZoneX = x;
	}
	b->midcutsceneTimer = 0;
	b->midcutsceneShakeTimer = 0;
	charStartBodyAttack(c, b->bodyAttack);
	if (BD(e)->isMidCutscene)
		charSetState(c, s, TENDERIZER_MID_CUTSCENE_START);
}

// Tenderizer.Active's setter, made inactive: its dust trails stop
static void tenderizerOnDeactivated(Enemy* e)
{
	struct BossState* b = B(e);
	if (!b->hasDust)
		return;
	for (int i = 0; i < 3; i++)
		if (b->dust[i])
			particleFXStopEmitters(b->dust[i]);
	b->hasDust = false;
	for (int i = 0; i < 3; i++)
		b->dust[i] = NULL;
}

// Its reactions only near the front of its lane (and never in the drive-by)
static bool tenderizerReactionsAvailable(const Enemy* e)
{
	return !e->boss->d->isMidCutscene && fabsf(pos(e).x - e->boss->roamCounterZoneX) <= 32;
}

// Tenderizer.Init's part
static void tenderizerSetup(Enemy* e, const AttackList* attacks)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	b->isTenderizer = true;
	b->bodyAttack = attackAt(attacks, d->bodyAttack);
	b->machineGunAttack = attackAt(attacks, d->machineGunAttack);
	b->dynamiteAttack = attackAt(attacks, d->dynamiteAttack);
	b->rollOverAttack = attackAt(attacks, d->rollOverAttack);
	animatorInit(&b->passenger, e->c.anim.set);
	b->passenger.audible = NULL; // (never told its audibility: always audible)
	b->passenger.onEvent = passengerEvent;
	b->passenger.eventCtx = e;
	e->c.facingLocked = true; // (HorizontalFlipped: always as it starts)
	e->c.boxAnimator = &b->passenger;
}

// Tenderizer.OnAttackOutcome (not Character's: no hit sparks), for every enemy: only its roll-over's hit sound
static bool cvtReplaceAttackOutcome(Character* c, Scene* s, const AttackResult* r)
{
	Enemy* e = (Enemy*)c;
	if (e->boss && isRatKing(e))
		return ratKingReplacesAttackOutcome(e);
	if (e->boss && isSlash(e))
		return slashReplacesAttackOutcome(e);
	extern bool superShredderReplacesOutcome(const Enemy* e);
	if (superShredderReplacesOutcome(e))
		return true;
	if (isMouserModel3(e))
		return mm3ReplacesAttackOutcome(e);
	if (e->boss && (isTokka(e) || isTempestra(e))) // (Tokka.OnAttackOutcome, Tempestra.OnAttackOutcome: nothing)
		return true;
	if (!isTenderizer(e))
		return false;
	if (r->result != RESULT_UNAFFECTED && r->valid && r->victim && attackResultDidDamage(r) && c->currentBodyAttack == e->boss->rollOverAttack)
		scenePlaySound(s, e->boss->d->rollOverHitSound);
	return true;
}
