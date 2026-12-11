// RatKing (included by enemy.c, after boss.inl): a BossHenchman whose charge grabs the player, swings them round and
// throws them; it summons rats one at a time, and from its perch plays the pied piper: waves of rats stampede across
// the arena (one that runs into a player bites on: a rat from the player's own pool). Its rats: jumper.inl's Rat.

enum {
	RATKING_GRAB_ANTIC = 28, RATKING_GRAB_ANTIC_REMOTE, RATKING_GRAB_ANTIC_RECOVERY, RATKING_GRAB, RATKING_GRAB_END,
	RATKING_SPAWN_RAT, RATKING_PIED_PIPER, RATKING_PIED_PIPER_RECOVERY,
};
enum { RATKING_ACTION_SPAWN_RAT = 4, RATKING_ACTION_PIED_PIPER = 5 };
enum { PIED_PIPER_CURVE, PIED_PIPER_BANDS, PIED_PIPER_BLOCKS };

#define PIED_PIPER_BANDS_STEPS     20.0f
#define PIED_PIPER_BLOCKS_OFFSET   10.0f
#define PIED_PIPER_BLOCKS_TIME     0.5f
#define PIED_PIPER_BLOCKS_INTERVAL 0.5f
#define STAMPEDE_TOP_OFFSET        20.0f

static bool isRatKing(const Enemy* e) { return F(e)->kind == ENEMY_RAT_KING; }
static void ratKingOnMissedGrab(Enemy* e, Scene* s);

static const AttackStats* ratKingAttack(const Enemy* e, int index) { return attackAt(e->c.scene->attacks, index); }

// GetGameObjectsOfType<Rat>: the scene's rats as of its first query this frame (the cache lasts the frame)
static void ratKingRatSnapshot(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (b->ratSnapshotSerial == s->tickSerial && b->ratSnapshotValid)
		return;
	b->ratSnapshotSerial = s->tickSerial;
	b->ratSnapshotValid = true;
	b->ratSnapshotCount = 0;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && isRat((Enemy*)o) &&
		    b->ratSnapshotCount < (int)(sizeof(b->ratSnapshot) / sizeof(b->ratSnapshot[0])))
			b->ratSnapshot[b->ratSnapshotCount++] = (Enemy*)o;
	}
}

// RatKing.CanSpawnRat: fewer of its own rats about than it may have
bool enemyRatKingCanSpawnRat(Enemy* e)
{
	Scene* s = e->c.scene;
	ratKingRatSnapshot(e, s);
	int n = 0;
	for (int i = 0; i < B(e)->ratSnapshotCount; i++)
		if (!B(e)->ratSnapshot[i]->locallyControlled) {
			n++;
		}
	return n < sceneMultiplayerInt(s, BD(e)->maxRatsSpawned);
}

// Its animation's anchor by name, global (AnimatedObject2d.TryGetAnchorPointByName: zero when it has none)
static bool ratKingAnchor(const Enemy* e, const char* name, float* outX, float* outY)
{
	const Character* c = &e->c;
	const AnimSet* set = c->anim.set;
	*outX = *outY = 0;
	if (!set)
		return false;
	const TanmFrame* fr = &set->frames[animatorFrame(&c->anim)];
	for (uint32_t k = 0; k < fr->anchorCount; k++) {
		const TanmAnchor* an = &set->anchors[fr->anchorFirst + k];
		if (strcmp(animString(set, an->name), name) != 0)
			continue;
		Vec3 p = { c->obj.pos.x + c->animOffset.x, c->obj.pos.y + c->animOffset.y, c->obj.pos.z + c->animOffset.z };
		*outX = p.x + (c->obj.flipped ? -(float)an->x : (float)an->x);
		*outY = (p.y - p.z) + (float)an->y;
		return true;
	}
	return false;
}

// RatKing.SpawnRat: one of its rats, where it says (it stops to do it)
static Enemy* ratKingSpawnRat(Enemy* e, Scene* s, Vec3 p, bool flipped)
{
	charResetSpeed(C(e));
	Enemy* rat = (Enemy*)sceneSpawnPooled(s, BD(e)->ratPool, p);
	if (!rat)
		return NULL;
	rat->ratOwner = e;
	charSetFlipped(&rat->c, flipped);
	return rat;
}

// The player's own rat pool (AddOwnedPool's, "Player<id>:" and the rat's template): ratOwnedPool is player 0's
static int ratKingOwnedPool(const Enemy* e, const Scene* s, int playerId)
{
	int base = BD(e)->ratOwnedPool;
	if (playerId == 0 || base < 0 || base >= s->poolCount || !s->pools[base].key)
		return playerId == 0 ? base : -1;
	const char* template = strchr(s->pools[base].key, ':');
	char want[96];
	snprintf(want, sizeof(want), "Player%d%s", playerId, template ? template : "");
	for (int i = 0; i < s->poolCount; i++)
		if (s->pools[i].key && !strcmp(s->pools[i].key, want))
			return i;
	return -1;
}

// RatKing.SpawnRatToGrab: a stampede rat ran into the player: one of the player's own rats bites on
void enemyRatKingSpawnRatToGrab(Enemy* e, Scene* s, Player* p)
{
	int pool = ratKingOwnedPool(e, s, p->playerId);
	if (pool < 0)
		return;
	Enemy* rat = (Enemy*)sceneSpawnPooled(s, pool, p->c.obj.pos);
	if (!rat)
		return;
	rat->ratOwner = e;
	ratBiteGrabPlayer(rat, s, p);
}

// The pied piper's patterns: where each wave comes from
static float ratKingScreenEdgeX(const Enemy* e, const Scene* s, bool left)
{
	Rect z = sceneScreenZone(s);
	float cx = s->camera->x + CAMERA_FRAME_W / 2.0f; // (CenterPos)
	(void)e;
	return left ? cx - (float)(z.w / 2) - 50.0f : cx + (float)(z.w / 2) + 50.0f;
}

static void ratKingStartStampedeCurve(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	bool left = b->piedPiperRatSpawnLeft;
	b->piedPiperSpawnPosition.x = ratKingScreenEdgeX(e, s, left);
	b->piedPiperSpawnDepthTop = (left ? d->attackPositionTopLeft[1] : d->attackPositionTopRight[1]) + STAMPEDE_TOP_OFFSET;
	b->piedPiperSpawnDepthHeight = (left ? d->attackPositionBottomLeft[1] - d->attackPositionTopLeft[1]
	                                     : d->attackPositionBottomRight[1] - d->attackPositionTopRight[1]) - STAMPEDE_TOP_OFFSET;
	b->piedPiperCurveTimer = (float)(sceneRandomDouble(s, "RatKing.StartPiedPiperStampedeCurve") * (3.14159265358979323846 / 2.0));
}

static void ratKingStartStampedeBands(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	bool left = b->piedPiperRatSpawnLeft;
	b->piedPiperSpawnPosition.x = ratKingScreenEdgeX(e, s, left);
	b->piedPiperSpawnPosition.y = left ? d->attackPositionBottomLeft[1] : d->attackPositionBottomRight[1];
	b->piedPiperSpawnDepthTop = left ? d->attackPositionTopLeft[1] : d->attackPositionTopRight[1];
}

static void ratKingStartStampedeBlocks(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	bool left = b->piedPiperRatSpawnLeft;
	b->piedPiperSpawnPosition.x = b->piedPiperSpawnPosition2.x = ratKingScreenEdgeX(e, s, left);
	b->piedPiperSpawnDepthTop = left ? d->attackPositionTopLeft[1] : d->attackPositionTopRight[1];
	b->piedPiperSpawnDepthHeight = left ? d->attackPositionBottomLeft[1] - d->attackPositionTopLeft[1]
	                                    : d->attackPositionBottomRight[1] - d->attackPositionTopRight[1];
	b->piedPiperSpawnPosition.y = b->piedPiperSpawnDepthTop + PIED_PIPER_BLOCKS_OFFSET;
	b->piedPiperSpawnPosition2.y = (left ? d->attackPositionBottomLeft[1] : d->attackPositionBottomRight[1]) - PIED_PIPER_BLOCKS_OFFSET;
	b->piedPiperBlocksTimer = PIED_PIPER_BLOCKS_TIME;
	b->piedPiperBlocksDoubleSpawn = true;
}

// RatKing.StartPiedPiperStampede(spawnLeft, pattern)
static void ratKingStartStampedeWith(Enemy* e, Scene* s, bool spawnLeft, int pattern)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	b->piedPiperRatSpawnLeft = spawnLeft;
	b->piedPiperPattern = pattern;
	b->piedPiperExtraRatCountToSpawn = sceneRandomNext(s, "RatKing.StartPiedPiperStampede") % 3 + 1;
	b->piedPiperExtraRatToSpawnTimer = sceneRandomFloat(s, "RatKing.StartPiedPiperStampede",
	                                                    d->piedPiperDuration / (float)b->piedPiperExtraRatCountToSpawn / 2.0f,
	                                                    d->piedPiperDuration / (float)b->piedPiperExtraRatCountToSpawn);
	b->piedPiperTimer = d->piedPiperDuration;
	if (pattern == PIED_PIPER_BANDS)
		b->piedPiperTimer += (d->piedPiperTimeBetweenBands - d->piedPiperSpawnFrequency) * 3.0f;
	b->piedPiperSpawnTimer = d->piedPiperSpawnFrequency;
	b->piedPiperSpawnPosition = (Vec3){ 0, 0, 0 };
	b->piedPiperSpawnPosition2 = (Vec3){ 0, 0, 0 };
	switch (pattern) {
	case PIED_PIPER_CURVE:  ratKingStartStampedeCurve(e, s); break;
	case PIED_PIPER_BANDS:  ratKingStartStampedeBands(e, s); break;
	case PIED_PIPER_BLOCKS: ratKingStartStampedeBlocks(e, s); break;
	}
	changeState(e, s, RATKING_PIED_PIPER);
}

// RatKing.StartPiedPiperStampede(): from a random side, in a random pattern
static void ratKingStartStampede(Enemy* e, Scene* s)
{
	bool left = sceneRandomDouble(s, "RatKing.StartPiedPiperStampede") > 0.5;
	int pattern = sceneRandomNext(s, "RatKing.StartPiedPiperStampede") % 3;
	ratKingStartStampedeWith(e, s, left, pattern);
}

// RatKing.SpawnPiedPiperRatsAtPos: a wave of stampeding rats, a column at random offsets, facing across
static void ratKingSpawnStampedeRats(Enemy* e, Scene* s, Vec3 p, int count, bool flipped)
{
	struct BossState* b = B(e);
	for (int i = 0; i < count; i++) {
		Enemy* rat = (Enemy*)sceneSpawnPooled(s, BD(e)->ratPiedPiperPool, p);
		if (!rat)
			continue;
		rat->ratOwner = e;
		charSetFlipped(&rat->c, flipped);
		ratSetupInStampede(rat, s);
		rat->c.obj.pos.y += ((float)i - (float)count / 2.0f) * 10.0f;
		float rx = (float)sceneRandomDouble(s, "RatKing.SpawnPiedPiperRatsAtPos") * 10.0f - 5.0f;
		float ry = (float)sceneRandomDouble(s, "RatKing.SpawnPiedPiperRatsAtPos") * 10.0f - 5.0f;
		rat->c.obj.pos.x += rx;
		rat->c.obj.pos.y += ry;
		const TanmAnim* an = &rat->c.anim.set->anims[rat->c.anim.anim];
		animatorSetFrame(&rat->c.anim, sceneRandomNext(s, "RatKing.SpawnPiedPiperRatsAtPos") % (int)an->frameCount);
		rat->c.scale = 1.0f + ((float)sceneRandomDouble(s, "RatKing.SpawnPiedPiperRatsAtPos") - 0.5f) * 0.1f;
		rat->locallyControlled = true;
		if (b->piedPiperRatCount < (int)(sizeof(b->piedPiperRats) / sizeof(b->piedPiperRats[0])))
			b->piedPiperRats[b->piedPiperRatCount++] = rat;
	}
}

static float groundHeightAt(const Scene* s, float x, float y) { return (float)physicsHeightAt(s->map, x, y, NULL); }

// RatKing.UpdatePiedPiperStampede: now and then an extra rat from among the stampede (one that stays), the time,
// then the pattern's waves
static void ratKingUpdateStampede(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	b->piedPiperExtraRatToSpawnTimer -= dt;
	if (b->piedPiperExtraRatToSpawnTimer < 0 && b->piedPiperExtraRatCountToSpawn > 0 && b->piedPiperRatCount > 0 &&
	    enemyRatKingCanSpawnRat(e)) {
		Enemy* r = b->piedPiperRats[sceneRandomNext(s, "RatKing.UpdatePiedPiperStampede") % b->piedPiperRatCount];
		Vec3 p = r->c.obj.pos;
		p.z = groundHeightAt(s, p.x, p.y);
		Rect z = sceneScreenZone(s);
		z = (Rect){ z.x + 16, z.y + 8, z.w - 32, z.h - 16 }; // (GetCollisionBounds().InflateExt(-16, -8))
		float px = p.x, py = p.y - p.z; // (To2D)
		if ((float)z.x <= px && px < (float)(z.x + z.w) && (float)z.y <= py && py < (float)(z.y + z.h)) {
			Enemy* rat = ratKingSpawnRat(e, s, p, b->piedPiperRatSpawnLeft);
			if (rat)
				charRepositionOutsideWalls(&rat->c, s);
			b->piedPiperExtraRatToSpawnTimer = sceneRandomFloat(s, "RatKing.UpdatePiedPiperStampede",
			                                                    b->piedPiperTimer / (float)b->piedPiperExtraRatCountToSpawn / 2.0f,
			                                                    b->piedPiperTimer / (float)b->piedPiperExtraRatCountToSpawn);
			b->piedPiperExtraRatCountToSpawn--;
		}
	}
	b->piedPiperTimer -= dt;
	if (b->piedPiperTimer <= 0) {
		changeState(e, s, RATKING_PIED_PIPER_RECOVERY);
		return;
	}
	bool flip = !b->piedPiperRatSpawnLeft;
	switch (b->piedPiperPattern) {
	case PIED_PIPER_CURVE:
		b->piedPiperCurveTimer += dt * 2.0f;
		b->piedPiperSpawnTimer -= dt;
		if (b->piedPiperSpawnTimer < 0) {
			float k = ((float)sin(b->piedPiperCurveTimer) + 1.0f) / 2.0f;
			b->piedPiperSpawnPosition.y = b->piedPiperSpawnDepthTop + k * b->piedPiperSpawnDepthHeight;
			b->piedPiperSpawnPosition.z = groundHeightAt(s, b->piedPiperSpawnPosition.x, b->piedPiperSpawnPosition.y);
			ratKingSpawnStampedeRats(e, s, b->piedPiperSpawnPosition, d->piedPiperRatCountPerWave, flip);
			b->piedPiperSpawnTimer = d->piedPiperSpawnFrequency;
		}
		break;
	case PIED_PIPER_BANDS:
		b->piedPiperSpawnTimer -= dt;
		if (b->piedPiperSpawnTimer < 0) {
			b->piedPiperSpawnPosition.z = groundHeightAt(s, b->piedPiperSpawnPosition.x, b->piedPiperSpawnPosition.y);
			ratKingSpawnStampedeRats(e, s, b->piedPiperSpawnPosition, d->piedPiperRatCountPerWave, flip);
			b->piedPiperSpawnPosition.y -= PIED_PIPER_BANDS_STEPS;
			b->piedPiperSpawnTimer = d->piedPiperSpawnFrequency;
			if (b->piedPiperSpawnPosition.y < b->piedPiperSpawnDepthTop) {
				b->piedPiperSpawnPosition.y = b->piedPiperRatSpawnLeft ? d->attackPositionBottomLeft[1] : d->attackPositionBottomRight[1];
				b->piedPiperSpawnTimer = d->piedPiperTimeBetweenBands;
			}
		}
		break;
	case PIED_PIPER_BLOCKS:
		b->piedPiperSpawnTimer -= dt;
		if (b->piedPiperSpawnTimer < 0) {
			b->piedPiperSpawnPosition.z = groundHeightAt(s, b->piedPiperSpawnPosition.x, b->piedPiperSpawnPosition.y);
			if (b->piedPiperBlocksDoubleSpawn)
				b->piedPiperSpawnPosition2.z = groundHeightAt(s, b->piedPiperSpawnPosition2.x, b->piedPiperSpawnPosition2.y);
			ratKingSpawnStampedeRats(e, s, b->piedPiperSpawnPosition, d->piedPiperRatCountPerWave, flip);
			if (b->piedPiperBlocksDoubleSpawn)
				ratKingSpawnStampedeRats(e, s, b->piedPiperSpawnPosition2, d->piedPiperRatCountPerWave, flip);
			b->piedPiperSpawnTimer = d->piedPiperSpawnFrequency;
		}
		b->piedPiperBlocksTimer -= dt;
		if (b->piedPiperBlocksTimer < 0) {
			b->piedPiperBlocksDoubleSpawn = !b->piedPiperBlocksDoubleSpawn;
			if (b->piedPiperBlocksDoubleSpawn)
				b->piedPiperSpawnPosition.y = b->piedPiperSpawnDepthTop + PIED_PIPER_BLOCKS_OFFSET;
			else
				b->piedPiperSpawnPosition.y = b->piedPiperSpawnDepthTop + b->piedPiperSpawnDepthHeight / 2.0f;
			b->piedPiperSpawnTimer = PIED_PIPER_BLOCKS_INTERVAL;
			b->piedPiperBlocksTimer = PIED_PIPER_BLOCKS_INTERVAL + PIED_PIPER_BLOCKS_TIME;
		}
		break;
	}
}

// ---- BossHenchman overrides ----

// RatKing.StartGrudgeReaction: against "several" players (one will do here), off to play the pied piper (when it
// can), else a charge
static void ratKingStartGrudgeReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	onStartedGrudgeReaction(e);
	if (isGrudgeAgainstMultiplePlayers(e, s) && b->piedPiperCooldownTimer <= 0) {
		b->piedPiperSavedPosition = pos(e);
		const float* pp = BD(e)->piedPiperPosition;
		startHop3D(e, s, RATKING_ACTION_PIED_PIPER, (Vec3){ pp[0], pp[1], pp[2] });
	} else {
		bossUpdateTarget(e, s);
		startAction(e, s, ACTION_CHARGE);
	}
}

// RatKing.SelectSpecial: the charge, or (now and then, off cooldown) the pied piper
static void ratKingSelectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	if (b->grudgeReactionActive) {
		b->specialCurrent = ACTION_CHARGE;
		return;
	}
	double r = sceneRandomDouble(s, "RatKing.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	if (r < (double)k || b->piedPiperCooldownTimer > 0) {
		b->specialCurrent = ACTION_CHARGE;
		return;
	}
	b->piedPiperSavedPosition = pos(e);
	startHop2D(e, s, RATKING_ACTION_PIED_PIPER, d->piedPiperPosition[0], d->piedPiperPosition[1]);
}

// RatKing.StartAction: a rat summoned, the pied piper, or BossHenchman's
static bool ratKingStartAction(Enemy* e, Scene* s, uint8_t action)
{
	if (!isRatKing(e))
		return false;
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case RATKING_ACTION_SPAWN_RAT:
		changeState(e, s, RATKING_SPAWN_RAT);
		return true;
	case RATKING_ACTION_PIED_PIPER:
		ratKingStartStampede(e, s);
		return true;
	}
	return false; // (BossHenchman.StartAction)
}

// RatKing.OnHopEnd (after BossHenchman's): at its perch, the pied piper
static void ratKingOnHopEnd(Enemy* e, Scene* s)
{
	if (B(e)->hopNextAction == RATKING_ACTION_PIED_PIPER)
		ratKingStartStampede(e, s);
}

// RatKing.IsGrudgeReactionAvailable: not mid-grab
static bool ratKingGrudgeReactionAllowed(const Enemy* e)
{
	uint8_t st = e->c.state;
	return st != RATKING_GRAB && st != RATKING_GRAB_ANTIC && st != RATKING_GRAB_ANTIC_RECOVERY &&
	       st != RATKING_GRAB_ANTIC_REMOTE && st != RATKING_GRAB_END;
}

// RatKing.ShouldIgnoreAttack: winding up its grab or charging, only a sliding kick touches it
bool enemyRatKingIgnoresDamage(const Enemy* e, const DamageInfo* d)
{
	if (!e->boss || !isRatKing(e) || !d->attack)
		return false;
	return (e->c.state == RATKING_GRAB_ANTIC || e->c.state == HENCH_CHARGE) && strcmp(d->attack->name, "PlayerSlidingKick") != 0;
}

// RatKing.OnAttackOutcome: its grab catching its target (it holds them), its swing's hits (it and its victim both
// freeze, the victim hurt besides); once it holds someone, its grab's other hits do nothing
static bool ratKingReplacesAttackOutcome(Enemy* e)
{
	struct BossState* b = B(e);
	b->ratKingSkipOutcome = b->hasGrabbedPlayer && e->c.currentAttack == ratKingAttack(e, BD(e)->grabAnticAttack);
	return b->ratKingSkipOutcome;
}

static void ratKingOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (b->ratKingSkipOutcome) {
		b->ratKingSkipOutcome = false;
		return;
	}
	if (!r->valid || !r->victim)
		return;
	const AttackStats* grab = ratKingAttack(e, BD(e)->grabAnticAttack);
	const AttackStats* swing = ratKingAttack(e, BD(e)->grabSwingAroundAttack);
	if (r->result == RESULT_HURT && c->currentAttack == grab && r->victim->kind == OBJ_PLAYER &&
	    (const Player*)r->victim == e->target && playerCanCurrentlyBeGrabbedForBigGrab((const Player*)r->victim)) {
		b->hasGrabbedPlayer = true;
		b->ratGrabTarget = (Player*)r->victim;
		playerStartRatKingGrab((Player*)r->victim, e, grab, BD(e)->swingMaxCount);
	}
	if ((r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN) && c->currentAttack == swing) {
		charStartFreeze(c, r->damage.freezeDuration, false);
		if (b->ratGrabTarget)
			charStartFreeze(&b->ratGrabTarget->c, r->damage.freezeDuration, false);
		if ((float)c->hp > swing->damage && b->ratGrabTarget)
			charHurtDirect(&b->ratGrabTarget->c, (int)swing->damage);
	}
}

// RatKing.ThrowTarget: the player it swung round, thrown from its hand that way
static void ratKingThrowTarget(Enemy* e, Scene* s, float dirX, float dirY)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	b->hasGrabbedPlayer = false;
	Player* t = b->ratGrabTarget;
	if (!t)
		return;
	float rx = t->c.obj.pos.x, ry = t->c.obj.pos.y; // (Position2D, unless the anchor's there)
	ratKingAnchor(e, "ThrowPoint", &rx, &ry);
	Vec3 v = { rx - pos(e).x, 0, -(ry - pos(e).y) };
	const AttackStats* a = ratKingAttack(e, BD(e)->ratKingThrowAttack);
	DamageInfo dmg = damageInfoGenerate(a, &c->obj);
	Impulse h = a->knockdownHorizontalImpulse, v2 = a->knockdownVerticalImpulse;
	Impulse depth = { h.speed * dirY, h.deceleration * dirY };
	h.speed *= fabsf(dirX);
	h.deceleration *= fabsf(dirX);
	static const float factors[2] = { 1, 1 };
	playerStartThrown(t, c, (Vec3){ pos(e).x + v.x, pos(e).y + v.y, pos(e).z + v.z }, c->obj.flipped ? -1.0f : 1.0f, h, v2,
	                  factors, depth, &dmg);
	playerEndRatKingGrab(t, &dmg);
}

// RatKing.AnimationMessageReceived: the throw, a summoned rat (at its hand, on the ground there), its grab's end
static bool ratKingOnAnimationEvent(Enemy* e, Scene* s, const char* event)
{
	struct BossState* b = B(e);
	if (!strcmp(event, "ThrowPlayer")) {
		if (b->ratGrabTarget) { // (ahead, or at the player to throw to if it's still in the cone)
			float dx, dy;
			throwDirection(e, b->playerToThrowTo, BD(e)->throwRange, BD(e)->throwAngle, &dx, &dy);
			ratKingThrowTarget(e, s, dx, dy);
		}
		return true;
	}
	if (!strcmp(event, "SpawnRat")) {
		float rx = pos(e).x, ry = pos(e).y;
		ratKingAnchor(e, "SpawnRatPoint", &rx, &ry);
		Vec3 p = { pos(e).x + (rx - pos(e).x), pos(e).y, pos(e).z - (ry - pos(e).y) };
		p.z = groundHeightAt(s, p.x, p.y);
		ratKingSpawnRat(e, s, p, e->c.obj.flipped);
		b->ratSpawned = true;
		b->ratRecoveryTimer = BD(e)->ratSpawnRecoveryTime;
		return true;
	}
	if (!strcmp(event, "FinishedGrab")) {
		b->checkGrab = true;
		return true;
	}
	return false;
}

// RatKing.OnSpecialGrabVictimInterrupt: its victim got away mid-grab
static void ratKingOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	uint8_t st = e->c.state;
	if ((st == RATKING_GRAB || st == RATKING_GRAB_ANTIC_REMOTE) && !isKO(e))
		changeState(e, s, ENEMY_IDLE);
}

// RatKing.Tick (after BossHenchman's): its stampede's rats gone, the pied piper's cooldown
static void ratKingTick(Enemy* e, float dt)
{
	struct BossState* b = B(e);
	for (int i = 0; i < b->piedPiperRatCount; i++)
		if (!b->piedPiperRats[i]->c.obj.active) {
			memmove(&b->piedPiperRats[i], &b->piedPiperRats[i + 1], (size_t)(b->piedPiperRatCount - i - 1) * sizeof(b->piedPiperRats[0]));
			b->piedPiperRatCount--;
			i--;
		}
	b->piedPiperCooldownTimer -= dt;
}

// RatKing.Reset (after BossHenchman's)
static void ratKingReset(Enemy* e)
{
	struct BossState* b = B(e);
	b->checkGrab = false;
	b->hasGrabbedPlayer = false;
	b->piedPiperCooldownTimer = 0;
}

// RatKing.CleanupSpawnedObjects (before Boss's): its rats killed or sent away
static void ratKingCleanupSpawnedObjects(Enemy* e, Scene* s, bool kill)
{
	ratKingRatSnapshot(e, s);
	for (int i = 0; i < B(e)->ratSnapshotCount; i++) {
		Enemy* r = B(e)->ratSnapshot[i];
		if (kill) {
			if (!isInStateKO(&r->c)) // (Enemy.Kill)
				changeState(r, s, koStateOf(r));
		} else {
			despawn(r, s);
		}
	}
}

// ---- States ----

// RatKing.StateRoaming (after BossHenchman's): every so often a rat
static void ratKingStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	henchStateRoaming(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		b->ratSpawningTimer = isEnraged(e) ? d->ratSpawnFrequencyEnraged : d->ratSpawnFrequencyNormal;
	} else if (step == STEP_TICK && !e->c.stateChanged) {
		b->ratSpawningTimer -= dt;
		if (b->ratSpawningTimer <= 0 && enemyRatKingCanSpawnRat(e)) {
			b->ratSpawningTimer = isEnraged(e) ? d->ratSpawnFrequencyEnraged : d->ratSpawnFrequencyNormal;
			startAction(e, s, RATKING_ACTION_SPAWN_RAT);
		}
	}
}

// RatKing.StateCharge (before BossHenchman's): armored; its target close ahead, it grabs
static void ratKingStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		break;
	case STEP_TICK: {
		if (!e->target) {
			changeState(e, s, ENEMY_IDLE);
			return;
		}
		float vx = e->target->c.obj.pos.x - pos(e).x, vy = e->target->c.obj.pos.y - pos(e).y;
		if (!(vx * vx + vy * vy < d->grabRange * d->grabRange))
			break;
		normalize(&vx, &vy);
		float fx = c->obj.flipped ? -1.0f : 1.0f;
		if (acos((double)(vx * fx + vy * 0)) < (double)(3.14159265f / 180.0f * (d->grabAngle / 2.0f)))
			changeState(e, s, RATKING_GRAB_ANTIC);
		break;
	}
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
	henchStateCharge(e, s, step, dt);
}

// RatKing.StateGrabAntic: a lunge back and up, its grab's attack; caught, it swings them; missed, it recovers
static void ratKingStateGrabAntic(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		c->currentAttack = ratKingAttack(e, BD(e)->grabAnticAttack);
		c->speed = (Vec3){ c->cls->groundHorizontalBounce.speed * (float)(-charHValue(c)), 0, c->cls->groundVerticalBounce.speed };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		b->checkGrab = false;
		break;
	case STEP_TICK:
		if (c->anim.finished && b->hasGrabbedPlayer)
			changeState(e, s, RATKING_GRAB);
		break;
	case STEP_POSTTICK:
		if (!b->checkGrab)
			break;
		if (e->target && !b->hasGrabbedPlayer) {
			ratKingOnMissedGrab(e, s); // (message 67 to itself)
			return;
		}
		if (!e->target) {
			ratKingOnMissedGrab(e, s);
			return;
		}
		b->checkGrab = false;
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Message 67: its grab missed (back to roaming, after its recovery)
static void ratKingOnMissedGrab(Enemy* e, Scene* s)
{
	changePattern(e, PATTERN_ROAM);
	changeState(e, s, RATKING_GRAB_ANTIC_RECOVERY);
}

static void ratKingStateGrabAnticRecovery(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Swingingchargemiss");
		b->grabRecoveryTimer = BD(e)->grabRecoveryTime;
		break;
	case STEP_TICK:
		b->grabRecoveryTimer -= dt;
		if (b->grabRecoveryTimer <= 0) {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		if (e->c.anim.finished)
			play(e, "Idle");
		break;
	}
}

// RatKing.StateGrab: swinging the player round (its swing hits whoever's about), so many times
static void ratKingStateGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmorNoKO = true;
		c->currentAttack = ratKingAttack(e, BD(e)->grabSwingAroundAttack);
		c->currentAttackDamage = damageInfoGenerate(c->currentAttack, &c->obj);
		play(e, BD(e)->swingAnim);
		b->swingCount = 0;
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			b->swingCount++;
			if (b->swingCount >= BD(e)->swingMaxCount)
				changeState(e, s, RATKING_GRAB_END);
			else
				animatorReplay(&c->anim);
		}
		break;
	case STEP_POSTTICK:
		if (b->ratGrabTarget)
			playerSetGrabReactionPosition(b->ratGrabTarget, pos(e));
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		c->currentAttack = NULL;
		c->currentAttackDamage.valid = false;
		b->hasGrabbedPlayer = false;
		break;
	}
}

// RatKing.StateGrabEnd: it turns to throw toward a player to throw at, or the middle of the screen, and lets go (its
// ThrowPlayer)
static void ratKingStateGrabEnd(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		b->playerToThrowTo = grabEndTurnToThrow(e, s, b->ratGrabTarget, BD(e)->throwRange, BD(e)->throwAngle);
		if (b->ratGrabTarget)
			playerPreEndRatKingGrab(b->ratGrabTarget);
		c->hasArmorNoKO = true;
		play(e, BD(e)->swingEndAnim);
		break;
	}
	case STEP_TICK:
		if (c->anim.finished) {
			changePattern(e, PATTERN_ROAM);
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		break;
	}
}

// RatKing.StateHop (after BossHenchman's): to and from its perch it can't be hurt; it leaves the screen's bounds
static void ratKingStateHop(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	henchStateHop(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		if (B(e)->hopNextAction == RATKING_ACTION_PIED_PIPER || c->previousState == RATKING_PIED_PIPER_RECOVERY)
			c->canBeHurt = false;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
	} else if (step == STEP_DESTRUCTOR) {
		c->canBeHurt = true;
		c->collisionMask |= COL_CAMERA;
	}
}

// RatKing.StateSpawnRat: its summon (the rat comes on its SpawnRat), then back to roaming
static void ratKingStateSpawnRat(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		b->ratSpawned = false;
		play(e, "Summon");
		break;
	case STEP_TICK:
		if (b->ratSpawned) {
			b->ratRecoveryTimer -= dt;
			if (b->ratRecoveryTimer <= 0)
				changeState(e, s, HENCH_ROAMING);
		}
		if (c->anim.finished && animIs(e, "Summon")) {
			c->hasArmor = false;
			play(e, "Idle");
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		stopAction(e, s);
		break;
	}
}

// RatKing.StatePiedPiper: on its perch, the flute; the stampede runs its course
static void ratKingStatePiedPiper(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->canBeHurt = false;
		play(e, "Fluteantic");
		scenePlaySound(s, BD(e)->ratSwarmSound);
		const float* pp = BD(e)->piedPiperPosition;
		c->obj.pos = (Vec3){ pp[0], pp[1], pp[2] };
		charResetSpeed(c);
		break;
	}
	case STEP_TICK:
		if (c->anim.finished && animIs(e, "Fluteantic")) {
			play(e, "FluteLoop");
			b->piedPiperFluteFX = fxSpawn(s, BD(e)->fluteNotesFXPath, c->obj.pos);
			if (b->piedPiperFluteFX) {
				fxPlay(b->piedPiperFluteFX, "Flutefx");
				b->piedPiperFluteFX->obj.flipped = c->obj.flipped;
			}
		}
		ratKingUpdateStampede(e, s, dt);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		if (b->piedPiperFluteFX)
			fxStopFX(b->piedPiperFluteFX);
		b->piedPiperCooldownTimer = BD(e)->piedPiperMinTimeBetween; // (StopPiedPiperStampede)
		break;
	}
}

// RatKing.StatePiedPiperRecovery: the flute put away, it hops back where it was
static void ratKingStatePiedPiperRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		play(e, "Fluterecovery");
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			startHop2D(e, s, ACTION_NONE, b->piedPiperSavedPosition.x, b->piedPiperSavedPosition.y);
			changePattern(e, PATTERN_ROAM);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		stopAction(e, s);
		break;
	}
}

static bool ratKingRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case HENCH_ROAMING:                ratKingStateRoaming(e, s, step, dt); return true;
	case HENCH_CHARGE:                 ratKingStateCharge(e, s, step, dt); return true;
	case HENCH_HOP:                    ratKingStateHop(e, s, step, dt); return true;
	case RATKING_GRAB_ANTIC:           ratKingStateGrabAntic(e, s, step, dt); return true;
	case RATKING_GRAB_ANTIC_RECOVERY:  ratKingStateGrabAnticRecovery(e, s, step, dt); return true;
	case RATKING_GRAB:                 ratKingStateGrab(e, s, step, dt); return true;
	case RATKING_GRAB_END:             ratKingStateGrabEnd(e, s, step, dt); return true;
	case RATKING_SPAWN_RAT:            ratKingStateSpawnRat(e, s, step, dt); return true;
	case RATKING_PIED_PIPER:           ratKingStatePiedPiper(e, s, step, dt); return true;
	case RATKING_PIED_PIPER_RECOVERY:  ratKingStatePiedPiperRecovery(e, s, step, dt); return true;
	}
	return false;
}
