// FootBlimp: an Enemy (not an EnemySpawn) that flies in from off screen with Foot riders hanging under it, drops them
// one after another on their hover boards, and flies back up and away. Included at the end of enemy.c.

enum { BLIMP_WAITING_TO_SPAWN = 18, BLIMP_INCOMING, BLIMP_OUTGOING };
#define BLIMP_MAX_SPAWNS ((int)(sizeof(((LvlEnemyFields*)0)->blimpSpawns) / sizeof(LvlBlimpSpawn)))

typedef struct BlimpState {
	Enemy* spawned[BLIMP_MAX_SPAWNS];   // _spawnedEnemies (NULL for an empty path)
	int    spawnedCount;
	float  dropTimer, stateProgress;
	Vec3   movementInitialPosition, movementTargetPositionDelta;
	int    currentSpawn;
} BlimpState;

static bool isBlimp(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_BLIMP; }

// FootBlimp.Init: never pushed back
static void blimpInit(Enemy* e)
{
	e->blimp = calloc(1, sizeof(BlimpState));
	e->c.canBePushedBack = false;
}

// Microsoft.Xna.Framework.Curve.Evaluate (as FNA has it): a cubic Hermite between the keys around the position;
// outside them, the first or last value (Constant), or along the end tangent (Linear). (The cycling loops aren't
// used by the curves here.)
static float curveEvaluate(const LvlCurveKey* keys, int count, int preLoop, int postLoop, float position)
{
	if (count <= 0)
		return 0;
	if (count == 1)
		return keys[0].value;
	const LvlCurveKey* first = &keys[0], *last = &keys[count - 1];
	if (position < first->position)
		return preLoop == CURVE_LOOP_LINEAR ? first->value - first->tangentIn * (first->position - position) : first->value;
	if (position > last->position)
		return postLoop == CURVE_LOOP_LINEAR ? last->value + last->tangentOut * (position - last->position) : last->value;
	const LvlCurveKey* prev = &keys[0];
	for (int i = 1; i < count; i++) {
		const LvlCurveKey* next = &keys[i];
		if (next->position >= position) {
			if (prev->continuity == CURVE_STEP)
				return position >= 1.0f ? next->value : prev->value;
			float t = (position - prev->position) / (next->position - prev->position);
			float t2 = t * t, t3 = t2 * t;
			return (2.0f * t3 - 3.0f * t2 + 1.0f) * prev->value + (t3 - 2.0f * t2 + t) * prev->tangentOut +
			       (3.0f * t2 - 2.0f * t3) * next->value + (t3 - t2) * next->tangentIn;
		}
		prev = next;
	}
	return 0;
}

// FootBlimp.Reset: no collisions at all, not moved by its body; waiting to come in
static void blimpReset(Enemy* e, Scene* s)
{
	Character* c = C(e);
	c->collisionType = 0; // (CollisionFlag.NONE)
	c->collisionMask = 0;
	c->collideWithNoTiles = true; // (CollideWithTiles NONE)
	c->displacementEnabled = false;
	charSetState(c, s, BLIMP_WAITING_TO_SPAWN);
}

// The current frame's anchor `i` (unflipped, local), as a 3D offset (Vector2.To3D: up is +Z)
static Vec3 blimpAnchor(const Enemy* e, int i)
{
	const Animator* a = &e->c.anim;
	if (!a->set)
		return (Vec3){ 0, 0, 0 };
	const TanmFrame* fr = &a->set->frames[animatorFrame(a)];
	if (i < 0 || i >= fr->anchorCount)
		return (Vec3){ 0, 0, 0 };
	const TanmAnchor* an = &a->set->anchors[fr->anchorFirst + i];
	return (Vec3){ an->x, 0, -an->y };
}

static int blimpFrameWidth(const Enemy* e)
{
	const Animator* a = &e->c.anim;
	return a->set ? a->set->frames[animatorFrame(a)].rectW : 0;
}

// FootBlimp.SpawnEnemy: rider `index` out of its pool, hanging at its anchor, in the camera block's wave (twice, as
// the game adds it), carried until it's dropped
static void blimpSpawnEnemy(Enemy* e, Scene* s, int index, Vec3 pos)
{
	BlimpState* b = e->blimp;
	const LvlBlimpSpawn* sp = &F(e)->blimpSpawns[index];
	Enemy* r = NULL;
	if (sp->pool >= 0) {
		SceneObject* o = sceneSpawnPooled(s, sp->pool, pos);
		if (o && o->kind == OBJ_ENEMY)
			r = (Enemy*)o;
	}
	if (r) {
		if (s->currentCameraBlock) {
			camBlockAddToWave((CamBlock*)s->currentCameraBlock, &r->c.obj);
			camBlockAddToWave((CamBlock*)s->currentCameraBlock, &r->c.obj);
		}
		enemySetupFromBlimp(r);
	}
	if (b->spawnedCount < BLIMP_MAX_SPAWNS)
		b->spawned[b->spawnedCount++] = r;
}

static void blimpRemoveSpawned(BlimpState* b, int i)
{
	for (int k = i; k < b->spawnedCount - 1; k++)
		b->spawned[k] = b->spawned[k + 1];
	b->spawnedCount--;
}

static float blimpDelay(Enemy* e, Scene* s, int i)
{
	const Range* r = &F(e)->blimpSpawns[i].delayRange; // (Range.GetRandomFloat, inlined)
	return sceneRandomFloat(s, "FootBlimp.StateIdle", r->min, r->max);
}

// Its way in (and out: the game's way out moves on the way in's curves and duration too)
static void blimpMove(Enemy* e, float dt)
{
	BlimpState* b = e->blimp;
	const LvlEnemyFields* f = F(e);
	b->stateProgress += dt / f->blimpInDuration;
	float k = b->stateProgress < 0 ? 0 : b->stateProgress > 1 ? 1 : b->stateProgress;
	Vec3 d = b->movementTargetPositionDelta;
	float x = fabsf(d.x) * curveEvaluate(f->blimpInCurveX, f->blimpInCurveXCount, f->blimpInCurveXPreLoop,
	                                      f->blimpInCurveXPostLoop, k) * (float)signi(d.x);
	float z = fabsf(d.z) * curveEvaluate(f->blimpInCurveZ, f->blimpInCurveZCount, f->blimpInCurveZPreLoop,
	                                      f->blimpInCurveZPostLoop, k) * (float)signi(d.z);
	Vec3 p0 = b->movementInitialPosition;
	C(e)->obj.pos = (Vec3){ p0.x + x, p0.y + 0, p0.z + z };
}

static bool blimpRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	BlimpState* b = e->blimp;
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (st) {
	case BLIMP_WAITING_TO_SPAWN:
		if (step == STEP_CONSTRUCTOR) {
			play(e, getIdleAnim(c));
			charSetBodyEnabled(c, s, false);
			charStopAnimation(c);
			c->shadowVisible = false;
		} else if (step == STEP_TICK) {
			changeState(e, s, BLIMP_INCOMING);
		}
		return true;
	case BLIMP_INCOMING:
		if (step == STEP_CONSTRUCTOR) {
			charSetBodyEnabled(c, s, true);
			charResetSpeed(c);
			c->anim.visible = true; // (Visible: shown again, still stopped on its idle frame)
			if (c->hasEquip)
				c->equip.visible = !c->equip.paused;
			c->shadowVisible = false; // ToggleShadow(HasShadow): false for every blimp
			int width = blimpFrameWidth(e);
			Vec3 initial = c->obj.initialPos;
			c->obj.pos = (Vec3){ initial.x - (float)width, initial.y, initial.z + f->blimpInCurveZAxisSize };
			for (int i = 0; i < f->blimpSpawnCount && i < BLIMP_MAX_SPAWNS; i++) {
				Vec3 an = blimpAnchor(e, i);
				blimpSpawnEnemy(e, s, i, (Vec3){ c->obj.pos.x + an.x, c->obj.pos.y + an.y, c->obj.pos.z + an.z });
			}
			b->movementInitialPosition = c->obj.pos;
			b->movementTargetPositionDelta = (Vec3){ initial.x - c->obj.pos.x, initial.y - c->obj.pos.y,
			                                         initial.z - c->obj.pos.z };
			b->stateProgress = 0;
		} else if (step == STEP_TICK) {
			blimpMove(e, dt);
			if (b->stateProgress >= 1) {
				changeState(e, s, ENEMY_IDLE);
				return true;
			}
			// (its riders hanging under it)
			for (int i = 0; i < b->spawnedCount; i++)
				if (b->spawned[i]) {
					Vec3 an = blimpAnchor(e, i);
					b->spawned[i]->c.obj.pos = (Vec3){ c->obj.pos.x + an.x, c->obj.pos.y + an.y, c->obj.pos.z + an.z };
				}
		}
		return true;
	case BLIMP_OUTGOING:
		if (step == STEP_CONSTRUCTOR) {
			int width = blimpFrameWidth(e);
			Vec3 to = { c->obj.initialPos.x + (float)width, c->obj.pos.y, c->obj.pos.z + f->blimpInCurveZAxisSize };
			b->movementInitialPosition = c->obj.pos;
			b->movementTargetPositionDelta = (Vec3){ to.x - c->obj.pos.x, to.y - c->obj.pos.y, to.z - c->obj.pos.z };
			b->stateProgress = 0;
		} else if (step == STEP_TICK) {
			blimpMove(e, dt);
			if (b->stateProgress >= 1) {
				e->isActiveInWave = false;
				enemySetActive(e, s, false); // (GameObject2d.Despawn)
			}
		}
		return true;
	case ENEMY_IDLE:
		// Enemy.StateIdle, then its drops: one rider after another, then off it goes
		baseStateIdle(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR) {
			charResetSpeed(c);
			for (int i = b->spawnedCount - 1; i >= 0; i--) // (RemoveAll null)
				if (!b->spawned[i])
					blimpRemoveSpawned(b, i);
			b->currentSpawn = 0;
			if (f->blimpSpawnCount > 0)
				b->dropTimer = blimpDelay(e, s, b->currentSpawn);
			c->localTimer = 0;
		} else if (step == STEP_TICK) {
			if (b->dropTimer > 0) {
				b->dropTimer -= dt;
				if (b->dropTimer <= 0) {
					if (b->spawnedCount > 0) {
						enemyForceSpawn(b->spawned[0], s);
						blimpRemoveSpawned(b, 0);
					}
					b->currentSpawn++;
					if (b->spawnedCount > 0 && b->currentSpawn < f->blimpSpawnCount)
						b->dropTimer = blimpDelay(e, s, b->currentSpawn);
					else
						c->localTimer = f->blimpPostDropDelay;
				}
			}
			if (c->localTimer > 0) {
				c->localTimer -= dt;
				if (c->localTimer <= 0)
					changeState(e, s, BLIMP_OUTGOING);
			}
		}
		return true;
	case ENEMY_KNOCKDOWN_FALL:
		// FootBlimp.StateKnockdownFall: down it goes, drifting back (unverified: no blimp is beaten in the recordings)
		if (step == STEP_CONSTRUCTOR) {
			c->maxSpeed = (Vec3){ f->blimpDeathHorizontalSpeed * (float)-charHValue(c), 0, -f->blimpDeathFallMaxSpeed };
			c->accel = (Vec3){ f->blimpDeathHorizontalAcceleration, 0, f->blimpDeathFallGravity };
			play(e, f->koAnim);
			charStartPreDeath(c, s);
		} else if (step == STEP_TICK) {
			charUpdatePreDeath(c, dt);
			if (!charIsFrozen(c) && !c->hasStartedHitReaction && c->currentHit.valid)
				c->hasStartedHitReaction = true;
			if (c->hasStartedHitReaction && !c->obj.visibleOnScreen)
				changeState(e, s, KO_STATE);
		} else if (step == STEP_DESTRUCTOR) {
			if (charIsDead(c))
				e->isActiveInWave = false;
		}
		return true;
	}
	return false;
}
