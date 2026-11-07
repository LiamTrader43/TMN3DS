// Super Shredder (a BossHenchman, the sixteenth stage's last boss). Mutagen makes him invincible (he blocks
// everything) until he's stunned: his super special is a mutagen defect (a burst of mutagen about him, then he's
// stunned a while). His standard attack is a shadow counter (a slash and a shadow clone of him flying ahead); his
// specials teleport him about: a fire trail (dashes across the arena, flames left behind, into a burst of fire
// all around), a face grab (he appears by a player and lunges, a player caught is thrown) and once enraged his
// shadow link (turrets of him at the arena's clone spots, fire sparks flying from them to him, respawning while
// he stands linked; all of them beaten, he's stunned). His effects play on two layers of his own set
// ("<anim>Fx1"/"<anim>Fx" in front, "<anim>Fx2" behind). Included at the end of enemy.c (after statue.inl).

enum { SS_MUTAGEN_DEFECT = 28, SS_STUNNED, SS_STUNNED_END, SS_FIRE_TRAIL, SS_SHADOW_LINK, SS_POST_SHADOW_LINK,
       SS_TELEPORT_OUT, SS_TELEPORT_IN, SS_BURST, SS_GRAB_START, SS_GRAB_ANTIC, SS_GRAB_ANTIC_REMOTE,
       SS_GRAB_ANTIC_RECOVERY, SS_GRAB };
enum { SS_ACTION_MUTAGEN_DEFECT = 4, SS_ACTION_FIRE_TRAIL, SS_ACTION_SHADOW_LINK, SS_ACTION_FACE_GRAB, SS_ACTION_BURST,
       SS_ACTION_TELEPORT_AWAY, SS_ACTION_TELEPORT_AWAY_THEN_TRAIL };
#define SS_MAX_CLONES 4
#define SS_NO_ACTION 0xFF

typedef struct SuperShredderState {
	const AttackStats* burstAttack, *mutagenAttack, *grabAnticAttack, *throwAttack;
	Animator           fgFX, bgFX;    // his effects' layers (drawing only)
	int*               fxAnims;       // per main animation: its front effect's, its back effect's (-1: none)
	int                wavesLeftToSpawn;
	bool               shadowLinkWasActivated;
	float              shadowLinkActivateCooldown, shadowLinkParticleTimer;
	Vec3               fireTrailDirection;
	int                fireTrailLeft;
	Vec3               teleportPos;
	Rect               battleZone;
	Breakable*         clones[SS_MAX_CLONES]; // (_clones: NULL once gone)
	float              cloneRegenTimers[SS_MAX_CLONES];
	int                cloneDelayOrder[SS_MAX_CLONES], cloneCount;
	float              cloneExtraShootDelay;
	float              fireTrailTargetPos[2];
	bool               hasGrabbedPlayer;
	Player*            grabTarget;
	bool               didDamage;     // _didDamage: a player damaged since his reset (no achievement for beating him)
	int                burstReceivedDamage, burstInterruptDamageThreshold;
	bool               stunActive;
	float              stunTimer, failsafeTimer;
	bool               mutagenDamageActive;
	float              grabCooldownTimer;
	uint8_t            teleportAction;
	// ParadoxShredder (survival's final boss: no shadow link, counter clones or stun)
	bool               paradox;
	const AttackStats* fireTrailAttack, *comboAttack1Grudge, *comboAttack2, *comboAttack3;
	int                mutagenDefectCounter;      // (_mutagenDefectStandardAttackCounter: drawn, never read)
	int                teleportCounter;           // close range attacks left before a teleport away
	bool               comboAttackHitTarget;
	int                previousLethalRiftVariant; // (-1: none yet)
	float              survivalOutroFailsafeTimer;
	bool               trailActive; // his trail (drawing only): afterimages in his trail color while he dashes
	struct {
		bool     visible;
		float    x, y;                // where his animator drew it (screen space: y less height)
		uint32_t frame;
		bool     flipped;
	} trailItems[3];                  // (MotionTrail.Items, oldest first: a circular list of 3)
	int                trailItemCount, trailItemFirst;
	float              trailIntervalTimer;
} SuperShredderState;

static bool isSuperShredder(const Enemy* e) { return e->boss && e->boss->ss; }
static SuperShredderState* SS(Enemy* e) { return e->boss->ss; }

static void superShredderFree(Enemy* e)
{
	if (e->boss->ss)
		free(e->boss->ss->fxAnims);
	free(e->boss->ss);
	e->boss->ss = NULL;
}

// HasMutagenInvincibility: until he's stunned (Paradox Shredder's: only in his mutagen defect)
static bool ssInvincible(const Enemy* e)
{
	const SuperShredderState* ss = e->boss->ss;
	return ss->paradox ? e->c.state == SS_MUTAGEN_DEFECT : !ss->stunActive;
}
static bool ssStunActive(const Enemy* e) { return e->boss->ss->stunActive; }
static bool isParadoxShredder(const Enemy* e) { return e->boss && e->boss->ss && e->boss->ss->paradox; }
static void psSelectCloseRangeAttack(Enemy* e, Scene* s, bool forGrudge);
static void psSpawnBurstAttack(Enemy* e, Scene* s);

static void superShredderInit(Enemy* e, const AttackList* attacks)
{
	SuperShredderState* ss = calloc(1, sizeof(SuperShredderState));
	e->boss->ss = ss;
	if (!ss)
		return;
	const LvlBoss* d = BD(e);
	ss->burstAttack = attackAt(attacks, d->ssBurstAttack);
	ss->mutagenAttack = attackAt(attacks, d->ssMutagenAttack);
	ss->grabAnticAttack = attackAt(attacks, d->ssGrabAnticAttack);
	ss->throwAttack = attackAt(attacks, d->ssThrowAttack);
	ss->fireTrailAttack = attackAt(attacks, d->ssFireTrailAttack);
	ss->paradox = d->psParadox != 0; // (ParadoxShredder.Init: his combo's attacks)
	ss->comboAttack1Grudge = attackAt(attacks, d->psComboAttack1Grudge);
	ss->comboAttack2 = attackAt(attacks, d->psComboAttack2);
	ss->comboAttack3 = attackAt(attacks, d->psComboAttack3);
	ss->previousLethalRiftVariant = -1;
	const AnimSet* set = e->c.anim.set;
	if (set) {
		animatorInit(&ss->fgFX, set);
		animatorInit(&ss->bgFX, set);
	}
	int n = set ? (int)set->hdr->animCount : 0;
	ss->fxAnims = malloc((size_t)(n > 0 ? n : 1) * 2 * sizeof(int));
	for (int i = 0; ss->fxAnims && i < n; i++) { // (_animationInfos)
		char buf[96];
		const char* name = animString(set, set->anims[i].name);
		snprintf(buf, sizeof(buf), "%sFx1", name);
		int fg = animFind(set, buf);
		if (fg < 0) {
			snprintf(buf, sizeof(buf), "%sFx", name);
			fg = animFind(set, buf);
		}
		snprintf(buf, sizeof(buf), "%sFx2", name);
		ss->fxAnims[i * 2] = fg;
		ss->fxAnims[i * 2 + 1] = animFind(set, buf);
	}
}

// The main animation's index by its exact name (the dictionary's key), or -1
static int ssAnimIndex(const Enemy* e, const char* name)
{
	const AnimSet* set = e->c.anim.set;
	for (int k = 0; set && k < (int)set->hdr->animCount; k++)
		if (!strcmp(animString(set, set->anims[k].name), name))
			return k;
	return -1;
}

// ApplyPushbackProperties: pushed back only once he's stunned
static void ssApplyPushbackProperties(Enemy* e)
{
	bool f = !ssInvincible(e);
	e->c.canBePushedBack = f;
	e->c.canPushbackBeMirrored = f;
}

// CalculateArena: from the collision layer's bottom up, the first wall in its middle column; the arena is below it
static void ssCalculateArena(Enemy* e, Scene* s)
{
	const CollisionMap* m = s->map;
	if (!m || !m->tileMasks)
		return;
	for (int row = m->height - 1; row >= 0; row--)
		if (mapTileMask(m, row * m->width + m->width / 2) & 0x0080) { // (WALL)
			Rect* z = &SS(e)->battleZone;
			z->x = 0;
			z->w = m->width * m->tileSize;
			z->y = row * m->tileSize;
			z->h = m->height * m->tileSize - z->y;
			return;
		}
}

// SuperShredder.Reset (after BossHenchman's)
static void superShredderReset(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	ss->wavesLeftToSpawn = 0;
	ss->cloneCount = 0;
	ss->cloneExtraShootDelay = 0;
	ssCalculateArena(e, s);
	ss->shadowLinkWasActivated = false;
	ss->shadowLinkParticleTimer = 0;
	ss->fireTrailDirection = (Vec3){ 0, 0, 0 };
	ss->fireTrailLeft = 0;
	ss->teleportPos = (Vec3){ 0, 0, 0 };
	ss->fireTrailTargetPos[0] = ss->fireTrailTargetPos[1] = 0;
	ss->hasGrabbedPlayer = false;
	ss->didDamage = false;
	ss->stunActive = false;
	ssApplyPushbackProperties(e);
	ss->mutagenDamageActive = false;
	ss->stunTimer = 0;
	ss->grabCooldownTimer = 0;
	ss->teleportAction = SS_NO_ACTION;
	ss->burstReceivedDamage = 0;
	ss->trailActive = false;
	ss->trailItemCount = ss->trailItemFirst = 0;
	ss->trailIntervalTimer = 0;
	if (ss->fgFX.set) {
		animatorReset(&ss->fgFX);
		animatorStop(&ss->fgFX);
		animatorReset(&ss->bgFX);
		animatorStop(&ss->bgFX);
	}
	if (ss->paradox) { // (ParadoxShredder.Reset, after the rest)
		const LvlBoss* d = BD(e);
		ss->mutagenDefectCounter = sceneRandomInt(s, "ParadoxShredder.Reset", (int)d->psMutagenDefectStandardAttackCountRequirement.min,
		                                          (int)d->psMutagenDefectStandardAttackCountRequirement.max); // (Range.GetRandomInt)
	}
}

// ScanMutagenAttack: the players whose boxes the mutagen's sphere (and its depth) reaches are hit
static void ssScanMutagenAttack(Enemy* e, Scene* s, Vec3 origin, float radius)
{
	SuperShredderState* ss = SS(e);
	const LvlBoss* d = BD(e);
	Character* c = C(e);
	c->canCurrentlyBeFrozen = false;
	for (int k = 0; k < s->playerCount; k++) {
		Player* p = s->players[k];
		Character* pc = p ? &p->c : NULL;
		if (!pc || !pc->obj.active || charIsDead(pc) || !pc->bodyEnabled)
			continue;
		for (int i = 0, n = charVulnBoxCount(pc); i < n; i++) {
			Rect b = charVulnBox(pc, i, false);
			if (b.x == 0 && b.y == 0 && b.w == 0 && b.h == 0) // (IsEmpty)
				continue;
			Range range = rangeOffset(d->ssMutagenDamageDepthRange, pos(e).y);
			if (rangeIntersects(range, charVulnBoxDepthAt(pc, i)) &&
			    charIntersectSphereHitbox(origin, radius, pc->obj.pos, b, pc->cls->vulnerabilityBoxDepth)) {
				DamageInfo dmg = damageInfoGenerate(ss->mutagenAttack, &c->obj);
				charApplyAttackDirect(pc, s, origin, &dmg, i);
			}
		}
	}
	c->canCurrentlyBeFrozen = true;
}

// MotionTrail.Tick (Trail(3, 0.05, 1)): every interval, a snapshot of his animator while dashing (an empty one
// otherwise, so a stopped trail fades out). Drawing only.
static void ssTickTrail(Enemy* e, float dt)
{
	SuperShredderState* ss = SS(e);
	if (ss->trailIntervalTimer > 0) {
		ss->trailIntervalTimer -= dt;
		return;
	}
	ss->trailIntervalTimer = 0.05f;
	int cap = (int)(sizeof(ss->trailItems) / sizeof(ss->trailItems[0]));
	int slot = ss->trailItemCount < cap ? (ss->trailItemFirst + ss->trailItemCount++) % cap : ss->trailItemFirst++ % cap;
	ss->trailItemFirst %= cap;
	memset(&ss->trailItems[slot], 0, sizeof(ss->trailItems[slot]));
	if (ss->trailActive) {
		const Character* c = &e->c;
		ss->trailItems[slot].visible = c->anim.visible;
		ss->trailItems[slot].x = c->obj.pos.x + c->animOffset.x;
		ss->trailItems[slot].y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
		ss->trailItems[slot].frame = animatorFrame(&c->anim);
		ss->trailItems[slot].flipped = c->obj.flipped;
	}
}

// SuperShredder.Tick (after the rest)
static void superShredderTick(Enemy* e, Scene* s, float dt)
{
	SuperShredderState* ss = SS(e);
	uint8_t st = e->c.state;
	if (ss->grabCooldownTimer > 0)
		ss->grabCooldownTimer -= dt;
	if (st != SS_SHADOW_LINK && st != SS_POST_SHADOW_LINK && st != SS_STUNNED && st != SS_STUNNED_END &&
	    st != SS_TELEPORT_OUT && st != SS_TELEPORT_IN && !ss->stunActive && ss->shadowLinkWasActivated &&
	    ss->shadowLinkActivateCooldown > 0) {
		ss->shadowLinkActivateCooldown -= dt;
		if (ss->shadowLinkActivateCooldown <= 0)
			ss->shadowLinkWasActivated = false;
	}
	if (ss->mutagenDamageActive)
		ssScanMutagenAttack(e, s, pos(e), BD(e)->ssMutagenDamageRadius);
	ssApplyPushbackProperties(e);
	if (ss->bgFX.set && ss->bgFX.visible)
		animatorTick(&ss->bgFX, dt);
	if (ss->fgFX.set && ss->fgFX.visible)
		animatorTick(&ss->fgFX, dt);
	ss->bgFX.paused = ss->fgFX.paused = e->c.anim.paused; // (ApplyAnimationProperties)
	ss->bgFX.playSpeed = ss->fgFX.playSpeed = e->c.anim.playSpeed;
	ssTickTrail(e, dt);
}

// SuperShredder.PlayAnimation (after Character's): his effects' layers
static void superShredderOnPlayAnimation(Enemy* e, const char* name, bool keepFrame, float speed)
{
	SuperShredderState* ss = SS(e);
	if (!ss->fgFX.set)
		return;
	int i = ssAnimIndex(e, name);
	stPlayLayered(e, &ss->bgFX, i >= 0 && ss->fxAnims ? ss->fxAnims[i * 2 + 1] : -1, keepFrame, speed);
	stPlayLayered(e, &ss->fgFX, i >= 0 && ss->fxAnims ? ss->fxAnims[i * 2] : -1, keepFrame, speed);
}

// StartStunned: the mutagen gone a while
static void ssStartStunned(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	ss->stunActive = true;
	ss->stunTimer = BD(e)->ssMutagenStunDuration;
	changeState(e, s, SS_STUNNED);
}

// SuperShredder.OnAttackOutcome (Character's not called while he holds someone): his grab catching his target
static void superShredderOnAttackOutcome(Enemy* e, const AttackResult* r)
{
	SuperShredderState* ss = SS(e);
	if (ss->hasGrabbedPlayer)
		return;
	if (attackResultDidDamage(r))
		ss->didDamage = true;
	if (r->valid && r->victim && r->result == RESULT_HURT && e->c.currentAttack == ss->grabAnticAttack &&
	    r->victim->kind == OBJ_PLAYER && (Player*)r->victim == e->target &&
	    playerCanCurrentlyBeGrabbedForBigGrab((const Player*)r->victim)) {
		ss->hasGrabbedPlayer = true;
		ss->grabTarget = (Player*)r->victim;
		playerStartSuperShredderGrab((Player*)r->victim, e, ss->grabAnticAttack);
	}
}

// ThrowTarget: the player in his hand thrown from it, that way
static void ssThrowTarget(Enemy* e, Scene* s, float dirX, float dirY)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	ss->hasGrabbedPlayer = false;
	Player* t = ss->grabTarget;
	if (!t)
		return;
	float rx = t->c.obj.pos.x, ry = t->c.obj.pos.y;
	ratKingAnchor(e, "ThrowPoint", &rx, &ry); // (Animator.TryGetAnchorPointByName)
	Vec3 v = { rx - pos(e).x, 0, -(ry - pos(e).y) };
	const AttackStats* a = ss->throwAttack;
	DamageInfo dmg = damageInfoGenerate(a, &c->obj);
	Impulse h = a->knockdownHorizontalImpulse, v2 = a->knockdownVerticalImpulse;
	Impulse depth = { h.speed * dirY, h.deceleration * dirY };
	h.speed *= fabsf(dirX);
	h.deceleration *= fabsf(dirX);
	static const float factors[2] = { 1, 1 };
	playerStartThrown(t, c, (Vec3){ pos(e).x + v.x, pos(e).y + v.y, pos(e).z + v.z }, c->obj.flipped ? -1.0f : 1.0f, h, v2,
	                  factors, depth, &dmg);
	playerEndSuperShredderGrab(t, &dmg);
}

// SuperShredder.AnimationMessageReceived (after the rest)
static void superShredderOnAnimationEvent(Enemy* e, Scene* s, const char* event)
{
	SuperShredderState* ss = SS(e);
	if (!strcmp(event, "MutagenOn")) {
		if (e->c.state == SS_MUTAGEN_DEFECT || e->c.state == SS_SHADOW_LINK)
			ss->mutagenDamageActive = true;
	} else if (!strcmp(event, "MutagenOff")) {
		ss->mutagenDamageActive = false;
	} else if (!strcmp(event, "TeleportOut")) {
		e->c.canBeHurt = false;
	} else if (!strcmp(event, "TeleportIn")) {
		e->c.canBeHurt = true;
	} else if (!strcmp(event, "ThrowPlayer")) {
		if (ss->grabTarget)
			ssThrowTarget(e, s, e->c.obj.flipped ? -1.0f : 1.0f, 0);
	}
}

// SuperShredder.ShouldIgnoreAttack: his grab's lunge ignores attacks
static bool superShredderIgnoresDamage(const Enemy* e, const DamageInfo* d)
{
	return d->attack && e->c.state == SS_GRAB_ANTIC && !e->boss->ss->paradox;
}

// SuperShredder.ApplyAttack: under his mutagen, attacks are blocked
static bool superShredderBlocksAttack(const Enemy* e, const DamageInfo* d) { return d->attack && ssInvincible(e); }

static void superShredderStartAction(Enemy* e, Scene* s, uint8_t action);

// SuperShredder.Hurt: hit in the roam pattern while standing, roaming or slashing (and not armored), he counters
static void superShredderBeforeHurt(Enemy* e, Scene* s)
{
	uint8_t st = e->c.state;
	if (B(e)->currentPattern == PATTERN_ROAM && e->c.canBeHurt && !charIsCurrentlyArmored(&e->c) &&
	    (st == ENEMY_IDLE || st == HENCH_ROAMING || st == HENCH_STANDARD_ATTACK)) {
		if (SS(e)->paradox) // (ParadoxShredder.StartCounterOnHurt: a close range attack)
			psSelectCloseRangeAttack(e, s, true);
		else
			superShredderStartAction(e, s, ACTION_STANDARD_ATTACK);
	}
}

// SuperShredder.SetupShadowCounterProjectile: one of the clone flights (at random), facing as he does, lasting its
// animation
static void ssSetupShadowCounterProjectile(Enemy* e, Scene* s, Projectile* p)
{
	char name[32];
	snprintf(name, sizeof(name), "ShadowcounterClone%d", sceneRandomInt(s, "SuperShredder.SetupShadowCounterProjectile", 1, 3));
	projectileSetAnim(p, name);
	charSetFlipped(&p->c, e->c.obj.flipped);
	p->overrideTimeLimit = projectileAnimDuration(p, name);
}

// SuperShredder.ShootProjectileAttack: his shadow counter's clone, from where he is (true: handled)
static bool superShredderShoot(Enemy* e, Scene* s, const AttackStats* pa, Vec3 dir)
{
	const AttackStats* std = B(e)->standardAttack;
	if (!std || std->projectileAttack < 0 || pa != attackAt(s->attacks, std->projectileAttack))
		return false;
	if (SS(e)->paradox) // (CanShadowCounter: not the Paradox Shredder)
		return true;
	Projectile* p = projectileSpawn(s, &e->c.obj, pa, (Vec3){ pos(e).x, pos(e).y + 0.01f, pos(e).z }, dir);
	if (p)
		ssSetupShadowCounterProjectile(e, s, p);
	return true;
}

// SetupFireTrailProjectile: it lasts its animation
static void ssSetupFireTrailProjectile(Projectile* p)
{
	const char* pre = p->data->preActiveAnimation, *act = p->data->activeAnimation;
	const AnimSet* set = p->c.anim.set;
	if (set && pre[0] && animFind(set, pre) >= 0)
		p->overrideTimeLimit = projectileAnimDuration(p, pre);
	else if (set && act[0] && animFind(set, act) >= 0)
		p->overrideTimeLimit = projectileAnimDuration(p, act);
}

// SpawnBurstAttack: sixteen flames all around
static void ssSpawnBurstAttack(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	if (ss->paradox) {
		psSpawnBurstAttack(e, s);
		return;
	}
	Vec3 p = pos(e);
	float step = 360.0f / 16.0f, a = step * 0.5f;
	for (int i = 0; i < 16; i++) {
		float r = 3.14159274f / 180.0f * a;
		float dx = (float)cos((double)r), dy = (float)sin((double)r);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		sceneRandomNext(s, "SuperShredder.SpawnBurstAttack"); // (its userdata)
		projectileSpawn(s, &e->c.obj, ss->burstAttack, p, (Vec3){ dx, dy, 0 });
		a += step;
	}
}

// SuperShredder.TryStartAttack: not while stunned
static bool superShredderCanStartAttack(const Enemy* e) { return !e->boss->ss->stunActive; }

// SuperShredder.SelectSpecial: his shadow link once enraged (then again after its cooldown); otherwise his face grab
// (when it's ready) or his fire trail
static void superShredderSelectSpecial(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	const LvlBoss* d = BD(e);
	if (!ss->paradox && !ss->shadowLinkWasActivated && isEnraged(e)) { // (CanShadowLink)
		ss->shadowLinkWasActivated = true;
		B(e)->specialCurrent = SS_ACTION_SHADOW_LINK;
		return;
	}
	double r = sceneRandomDouble(s, "SuperShredder.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	B(e)->specialCurrent = r < (double)k && ss->grabCooldownTimer <= 0 ? SS_ACTION_FACE_GRAB : SS_ACTION_FIRE_TRAIL;
}

// NextFireTrailDirection: toward the far side of the arena, at a random height
static Vec3 ssNextFireTrailDirection(Enemy* e, Scene* s)
{
	Rect z = SS(e)->battleZone;
	int random = sceneRandomInt(s, "SuperShredder.NextFireTrailDirection", z.y, z.y + z.h);
	float vx = (float)((float)(z.x + z.w / 2) > pos(e).x ? z.w : 0) - pos(e).x, vy = (float)random - pos(e).y;
	if (fabsf(vx) < 0.0001f && fabsf(vy) < 0.0001f) {
		vx = 1;
		vy = 0;
	} else {
		shNormalized(&vx, &vy);
	}
	return (Vec3){ vx, vy, 0 };
}

// FindRandomTarget: a player (at random) still up (for a grab: one that can be grabbed)
static Player* ssFindRandomTarget(Enemy* e, Scene* s, bool forGrab)
{
	(void)e;
	Player* list[SCENE_MAX_PLAYERS];
	int n = 0;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (p && p->c.obj.active && !charIsDead(&p->c) && (!forGrab || charCanCurrentlyBeGrabbed(&p->c)))
			list[n++] = p;
	}
	return n > 0 ? list[sceneRandomInt(s, "SuperShredder.FindRandomTarget", 0, n - 1)] : NULL;
}

static void ssStartTeleport(Enemy* e, Scene* s, Vec3 at, bool flipped, uint8_t action)
{
	SuperShredderState* ss = SS(e);
	ss->teleportPos = at;
	charSetFlipped(&e->c, flipped);
	ss->teleportAction = action;
	changeState(e, s, SS_TELEPORT_OUT);
}

// StartTeleportToRandomPosition: somewhere on screen clear of walls, well away from him (or back where he started)
static void ssStartTeleportToRandomPosition(Enemy* e, Scene* s, uint8_t action)
{
	const LvlBoss* d = BD(e);
	int n = 30;
	bool found = false;
	Vec3 v = { 0, 0, 0 };
	while (--n > 0 && s->camera) {
		v = stRectRandom(s, "SuperShredder.StartTeleportToRandomPosition", sceneScreenZone(s));
		Rect r = rectOffset(d->ssCollisionBox, (int)v.x, (int)v.y);
		r = (Rect){ r.x - 16, r.y - 16, r.w + 32, r.h + 32 };
		if (!sceneRectCollidesWithTiles(s, r, 0x0083, true) && fabsf(v.x - pos(e).x) >= 80.0f && fabsf(v.y - pos(e).y) >= 32.0f) {
			found = true;
			break;
		}
	}
	if (!found)
		v = e->c.obj.initialPos;
	SS(e)->grabCooldownTimer = sceneRandomFloat(s, "SuperShredder.StartTeleportToRandomPosition", d->ssGrabCooldownAfterRandomTeleport.min,
	                                            d->ssGrabCooldownAfterRandomTeleport.max);
	ssStartTeleport(e, s, v, e->c.obj.flipped, action);
}

// SuperShredder.StartAction
static void superShredderStartAction(Enemy* e, Scene* s, uint8_t action)
{
	SuperShredderState* ss = SS(e);
	const LvlBoss* d = BD(e);
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case SS_ACTION_MUTAGEN_DEFECT:
		changeState(e, s, SS_MUTAGEN_DEFECT);
		break;
	case SS_ACTION_BURST:
		changeState(e, s, SS_BURST);
		break;
	case SS_ACTION_FIRE_TRAIL:
		changeState(e, s, SS_FIRE_TRAIL);
		break;
	case SS_ACTION_FACE_GRAB: {
		Player* p = ssFindRandomTarget(e, s, ss->paradox);
		e->currentAttackReach = charGetAttackReach(&e->c, ss->grabAnticAttack);
		if (p) {
			setTarget(e, s, p);
			CombatRing* r = ring(p);
			Vec3 v = p->c.obj.pos.x > (float)(ss->battleZone.x + ss->battleZone.w / 2) ? slotPosition(&r->slots[0], s, e)
			                                                                          : slotPosition(&r->slots[1], s, e);
			ssStartTeleport(e, s, v, v.x > p->c.obj.pos.x, action);
		} else {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
	case SS_ACTION_SHADOW_LINK: {
		if (ss->paradox) { // (CanShadowLink)
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		Vec3 v;
		if (d->ssCloneSpawnCount == 0) {
			v = (Vec3){ (float)(ss->battleZone.x + ss->battleZone.w / 2), (float)(ss->battleZone.y + ss->battleZone.h / 2), 0 };
		} else {
			const float(*spots)[3] = &d->ssCloneSpawn0;
			float x = 0, y = 0;
			for (int i = 0; i < d->ssCloneSpawnCount; i++) {
				x += spots[i][0];
				y += spots[i][1];
			}
			float inv = 1.0f / (float)d->ssCloneSpawnCount;
			v = (Vec3){ x * inv, y * inv, 0 };
		}
		ssStartTeleport(e, s, v, e->c.obj.flipped, action);
		break;
	}
	case SS_ACTION_TELEPORT_AWAY:
		ssStartTeleportToRandomPosition(e, s, SS_NO_ACTION);
		break;
	case SS_ACTION_TELEPORT_AWAY_THEN_TRAIL:
		ssStartTeleportToRandomPosition(e, s, SS_ACTION_FIRE_TRAIL);
		break;
	default:
		bossBaseStartAction(e, s, action);
		break;
	}
}

// SuperShredder.StopAction (true: handled): coming back from a teleport, just the attack cooldown
static bool superShredderStopAction(Enemy* e, Scene* s)
{
	if (e->c.state != SS_TELEPORT_IN)
		return false;
	e->attackCooldownTimer = F(e)->attackCooldown[s->difficulty];
	return true;
}

// SuperShredder.OnSpecialGrabVictimInterrupt: the player in his grab got away (or was thrown)
static void superShredderOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s)
{
	if ((e->c.state == SS_GRAB || e->c.state == SS_GRAB_ANTIC_REMOTE) && !charIsDead(&e->c)) {
		stopAction(e, s);
		changeState(e, s, ENEMY_IDLE);
	}
}

// DeactivateShadowLinkClones: his turrets still up beaten (Kill) or gone (Despawn)
static void ssDeactivateShadowLinkClones(Scene* s, bool kill)
{
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (!breakableIsShredderClone(o) || !o->active || charIsDead(&((Breakable*)o)->c))
			continue;
		if (kill)
			breakableKill((Breakable*)o, s);
		else
			breakableCloneDespawn((Breakable*)o, s);
	}
}

// SpawnShadowLinkClone: one of his turrets at a spot
static Breakable* ssSpawnShadowLinkClone(Enemy* e, Scene* s, const float* at, int index, float shootDelay)
{
	SceneObject* o = sceneSpawnPooled(s, BD(e)->ssClonePool, (Vec3){ at[0], at[1], at[2] });
	if (!o || !breakableIsShredderClone(o))
		return NULL;
	Breakable* b = (Breakable*)o;
	b->cloneIndex = index;
	b->cloneExtraShootDelay = shootDelay;
	b->cloneCreator = e;
	return b;
}

// SuperShredder.ShadowLinkRegenCurrent: his turrets' respawn delay (shorter with more players up)
static float ssShadowLinkRegenCurrent(Enemy* e, Scene* s)
{
	const LvlBoss* d = BD(e);
	int n = 0;
	for (int i = 0; i < s->playerCount; i++)
		if (s->players[i] && s->players[i]->c.obj.active && !charIsDead(&s->players[i]->c))
			n++;
	return n <= 1 ? d->ssShadowLinkRegenSinglePlayer : n <= 3 ? d->ssShadowLinkRegenTwoPlayer : d->ssShadowLinkRegenFourPlayer;
}

// After-image FX: a pooled effect of his set playing one of his animations
static void ssSpawnAfterImage(Enemy* e, Scene* s, float dy, const char* anim)
{
	SceneObject* o = sceneSpawnPooled(s, BD(e)->ssAfterImagePool, (Vec3){ pos(e).x, pos(e).y + dy, pos(e).z });
	if (!o || o->kind != OBJ_FX)
		return;
	FX* fx = (FX*)o;
	fx->obj.flipped = e->c.obj.flipped;
	fxSetAnimation(fx, anim);
}

// ---- States ----

static void ssStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_TICK && SS(e)->stunActive) {
		changeState(e, s, SS_STUNNED);
		return;
	}
	bossStateIdle(e, s, step, dt);
}

static void ssStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	henchStateRoaming(e, s, step, dt);
	if (step == STEP_TICK && !e->hasSeekDestination) {
		Character* c = C(e);
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	}
}

// OnMutagenDefectEnd: he's stunned (the Paradox Shredder teleports away)
static void ssOnMutagenDefectEnd(Enemy* e, Scene* s)
{
	if (SS(e)->paradox)
		ssStartTeleportToRandomPosition(e, s, SS_NO_ACTION);
	else
		ssStartStunned(e, s);
}

static void ssStateMutagenDefect(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (ss->paradox) // (ParadoxShredder.StateMutagenDefect)
			ss->mutagenDefectCounter = sceneRandomInt(s, "ParadoxShredder.StateMutagenDefect",
			                                          (int)d->psMutagenDefectStandardAttackCountRequirement.min,
			                                          (int)d->psMutagenDefectStandardAttackCountRequirement.max);
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, d->ssMutagenDefectStartAnim[0] ? d->ssMutagenDefectStartAnim : d->ssMutagenDefectLoopAnim);
		c->localTimer = d->ssMutagenDefectLoopDuration > 0 ? d->ssMutagenDefectLoopDuration : animDurationByName(e, d->ssMutagenDefectLoopAnim);
		c->hasArmorNoKO = true;
		break;
	case STEP_TICK:
		if (animIs(e, d->ssMutagenDefectStartAnim)) {
			if (c->anim.finished)
				play(e, d->ssMutagenDefectLoopAnim);
		} else if (animIs(e, d->ssMutagenDefectLoopAnim)) {
			if (!c->anim.paused)
				c->localTimer -= dt;
			if (c->localTimer <= 0) {
				if (d->ssMutagenDefectEndAnim[0])
					play(e, d->ssMutagenDefectEndAnim);
				else
					ssOnMutagenDefectEnd(e, s);
			}
		} else if (animIs(e, d->ssMutagenDefectEndAnim) && c->anim.finished) {
			ssOnMutagenDefectEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		ss->mutagenDamageActive = false;
		stopAction(e, s);
		break;
	}
}

static void ssStateStunned(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (!animIs(e, BD(e)->ssStunnedAnim))
			play(e, BD(e)->ssStunnedAnim);
		break;
	case STEP_TICK:
		ss->stunTimer -= dt;
		if (ss->stunTimer <= 0)
			changeState(e, s, SS_STUNNED_END);
		break;
	}
}

static void ssStateStunnedEnd(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		SS(e)->stunActive = false;
		play(e, BD(e)->ssStunnedEndAnim);
		break;
	case STEP_TICK:
		if (e->c.anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void ssStateBurst(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		ss->burstReceivedDamage = 0;
		ss->burstInterruptDamageThreshold = sceneRandomInt(s, "SuperShredder.StateBurst", (int)d->ssBurstInterruptDamageThreshold.min,
		                                                   (int)d->ssBurstInterruptDamageThreshold.max);
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		if (d->ssBurstDelayBeforeFirstAttack > 0) {
			shSetAnim(e, c->cls->idleAnim);
			c->localTimer = d->ssBurstDelayBeforeFirstAttack;
		} else {
			shSetAnim(e, d->ssBurstStartAnim);
			c->localTimer = 0;
		}
		ss->wavesLeftToSpawn = sceneRandomInt(s, "SuperShredder.StateBurst", (int)d->ssBurstWavesToSpawn.min, (int)d->ssBurstWavesToSpawn.max);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK:
		bossSetAnimationSpeed(e, enragedFactor(e));
		if (animIs(e, c->cls->idleAnim)) {
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				shSetAnim(e, d->ssBurstStartAnim);
		} else if (animIs(e, d->ssBurstStartAnim)) {
			if (c->anim.finished) {
				shSetAnim(e, d->ssBurstLoopAnim);
				ss->burstReceivedDamage = 0;
			}
		} else if (animIs(e, d->ssBurstLoopAnim)) {
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				c->localTimer = d->ssBurstDelayBetweenWaves / enragedFactor(e);
				ss->wavesLeftToSpawn--;
				ssSpawnAfterImage(e, s, 0.1f, d->ssBurstStartFXAnim);
				ssSpawnBurstAttack(e, s);
				if (ss->wavesLeftToSpawn <= 0)
					shSetAnim(e, d->ssBurstEndAnim);
			}
			if (ss->burstInterruptDamageThreshold > 0 && ss->burstReceivedDamage >= ss->burstInterruptDamageThreshold) {
				if (ss->paradox) // (OnBurstInterrupt: the Paradox Shredder's, a close range attack)
					psSelectCloseRangeAttack(e, s, true);
				else
					ssStartTeleportToRandomPosition(e, s, SS_NO_ACTION);
			}
		} else if (c->anim.finished) {
			c->wasStateInterrupted = false;
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		if (ss->fgFX.set)
			animatorStop(&ss->fgFX);
		ss->burstReceivedDamage = 0;
		break;
	}
}

static void ssStateOutro(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	bossStateOutro(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR) {
		play(e, BD(e)->ssKOLoopAnim);
		if (!ss->paradox && !ss->didDamage)
			achievementUnlock(ACH_WHO_NEEDS_A_DOCK);
		if (ss->paradox) // (ParadoxShredder.StateOutro: out of the wave by then, whatever his cutscene does)
			ss->survivalOutroFailsafeTimer = 15;
	} else if (step == STEP_TICK && ss->paradox) {
		ss->survivalOutroFailsafeTimer -= dt;
		if (ss->survivalOutroFailsafeTimer <= 0 && e->isActiveInWave) {
			e->isActiveInWave = false;
			play(e, F(e)->downAnim);
		}
	}
}

// ChargeDirection
static void ssChargeDirection(Enemy* e, Vec3 dir, float speed)
{
	e->c.maxSpeed = (Vec3){ dir.x * speed, dir.y * speed, dir.z * speed };
}

static void ssStateFireTrail(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	float speed = d->ssFireTrailSpeed * enragedFactor(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		ss->trailActive = true;
		ss->fireTrailDirection = ssNextFireTrailDirection(e, s);
		if ((ss->fireTrailDirection.x > 0) != isFacingRight(e))
			play(e, c->cls->turnAnim);
		else
			play(e, d->ssFireTrailStartAnim);
		charResetSpeed(c);
		ss->fireTrailLeft = sceneRandomInt(s, "SuperShredder.StateFireTrail", (int)d->ssFireTrailChargeCount.min, (int)d->ssFireTrailChargeCount.max);
		ss->failsafeTimer = 7;
		c->hasArmorNoKO = true;
		break;
	case STEP_TICK:
		if (animIs(e, c->cls->turnAnim)) {
			if (c->anim.finished) {
				charSetFlipped(c, !c->obj.flipped);
				play(e, d->ssFireTrailStartAnim);
			}
		} else if (animIs(e, d->ssFireTrailStartAnim) || animIs(e, d->ssFireTrailTurnAnim)) {
			if (c->anim.finished) {
				if (animIs(e, d->ssFireTrailTurnAnim))
					charSetFlipped(c, !c->obj.flipped);
				ssChargeDirection(e, ss->fireTrailDirection, speed);
				play(e, d->ssFireTrailLoopAnim);
				c->localTimer = d->ssFireTrailDelayBetweenFlames;
			}
		} else if (animIs(e, d->ssFireTrailLoopAnim)) {
			if (ss->fireTrailLeft > 0 && (c->col.correction.x != 0 || c->col.camera.x != 0)) {
				charResetSpeed(c);
				ss->fireTrailLeft--;
				if (ss->fireTrailLeft <= 0) {
					charSetFlipped(c, !c->obj.flipped);
					Rect z = ss->battleZone;
					float start = (float)(z.y - d->ssCollisionBox.y);
					float end = (float)(z.y + z.h - (d->ssCollisionBox.y + d->ssCollisionBox.h));
					float random = sceneRandomFloat(s, "SuperShredder.StateFireTrail", start, end);
					int ox = sceneRandomInt(s, "SuperShredder.StateFireTrail", -32, 32);
					ss->fireTrailTargetPos[0] = (float)(z.x + z.w / 2 + ox);
					ss->fireTrailTargetPos[1] = random;
					play(e, d->ssFireTrailLoopAnim);
				} else {
					ss->fireTrailDirection = ssNextFireTrailDirection(e, s);
					play(e, d->ssFireTrailTurnAnim);
				}
			} else if (ss->fireTrailLeft <= 0) {
				float vx = ss->fireTrailTargetPos[0] - pos(e).x, vy = ss->fireTrailTargetPos[1] - pos(e).y;
				float num = (float)sqrt((double)(vx * vx + vy * vy));
				float nx = vx, ny = vy;
				if (num > 0) {
					float inv = 1.0f / num;
					nx *= inv;
					ny *= inv;
				}
				if (fabsf(nx) < 0.0001f && fabsf(ny) < 0.0001f) {
					nx = 1;
					ny = 0;
				}
				float num2 = speed;
				bool flag = false;
				if (dt > 0 && num2 * dt > num) {
					flag = true;
					num2 = num / dt;
				}
				moveInDirection(e, nx, ny, num2, 0, true);
				if (flag || c->col.correction.x != 0 || c->col.camera.x != 0)
					play(e, d->ssFireTrailEndAnim);
			} else {
				if (ss->fireTrailLeft > 0 && animIs(e, d->ssFireTrailLoopAnim) &&
				    (ss->fireTrailDirection.x != 0 || ss->fireTrailDirection.y != 0 || ss->fireTrailDirection.z != 0) &&
				    c->speed.x == 0 && c->speed.y == 0 && c->speed.z == 0)
					ssChargeDirection(e, ss->fireTrailDirection, speed);
				c->localTimer -= dt;
				if (c->localTimer <= 0) {
					c->localTimer = d->ssFireTrailDelayBetweenFlames;
					Projectile* p = projectileSpawn(s, &c->obj, ss->fireTrailAttack, pos(e), (Vec3){ 0, 0, 0 });
					if (p)
						ssSetupFireTrailProjectile(p);
					c->hasArmorNoKO = false;
				}
			}
		} else if (animIs(e, d->ssFireTrailEndAnim)) {
			charResetSpeed(c);
			if (c->anim.finished) {
				superShredderStartAction(e, s, SS_ACTION_BURST); // (OnFireTrailEnd)
				break;
			}
		}
		ss->failsafeTimer -= dt;
		if (ss->failsafeTimer <= 0)
			superShredderStartAction(e, s, SS_ACTION_BURST);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		ss->trailActive = false;
		if (c->nextState != SS_BURST)
			stopAction(e, s);
		break;
	}
}

static void ssStateTeleportOut(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		if (ss->paradox) { // (ParadoxShredder.StateTeleportOut)
			const LvlBoss* d = BD(e);
			ss->teleportCounter = sceneRandomInt(s, "ParadoxShredder.StateTeleportOut", (int)d->psTeleportStandardAttackCountRequirement.min,
			                                     (int)d->psTeleportStandardAttackCountRequirement.max);
		}
		charStopAnimation(c);
		if (ss->fgFX.set) {
			animatorStop(&ss->fgFX);
			animatorStop(&ss->bgFX);
		}
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		int i = ssAnimIndex(e, "TeleportOut");
		int fg = i >= 0 && ss->fxAnims ? ss->fxAnims[i * 2] : -1;
		if (fg >= 0) {
			ssSpawnAfterImage(e, s, 0.01f, "TeleportOut");
			ssSpawnAfterImage(e, s, 0.02f, animString(c->anim.set, c->anim.set->anims[fg].name));
		}
		c->canBeHurt = false;
		c->localTimer = BD(e)->ssTeleportBackInDelay;
		break;
	}
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, SS_TELEPORT_IN);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void ssStateTeleportIn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "TeleportIn");
		c->obj.pos = ss->teleportPos;
		sceneInvalidate(s, &c->obj);
		c->canBeHurt = false;
		if (ss->teleportAction != SS_NO_ACTION)
			c->hasArmor = true;
		break;
	case STEP_TICK:
		if (!c->anim.finished)
			break;
		switch (ss->teleportAction) {
		case SS_ACTION_BURST:         changeState(e, s, SS_BURST); return;
		case SS_ACTION_SHADOW_LINK:   changeState(e, s, SS_SHADOW_LINK); return;
		case SS_ACTION_FACE_GRAB:     changeState(e, s, SS_GRAB_START); return;
		case SS_ACTION_FIRE_TRAIL:    changeState(e, s, SS_FIRE_TRAIL); return;
		}
		bossUpdateTarget(e, s);
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		c->wasStateInterrupted = false;
		onAttackEnd(e, s);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->canBeHurt = true;
		stopAction(e, s);
		ss->teleportAction = SS_NO_ACTION;
		break;
	}
}

static void ssStateShadowLink(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	const float(*spots)[3] = &d->ssCloneSpawn0;
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, d->ssShadowLinkBarrierStartAnim);
		ss->cloneCount = d->ssCloneSpawnCount;
		for (int k = 0; k < ss->cloneCount; k++) {
			ss->cloneDelayOrder[k] = k;
			ss->cloneRegenTimers[k] = 0;
		}
		shuffleInts(s, "Helpers.Shuffle", ss->cloneDelayOrder, ss->cloneCount);
		ss->cloneExtraShootDelay = 0;
		for (int l = 0; l < ss->cloneCount; l++)
			ss->clones[l] = ssSpawnShadowLinkClone(e, s, spots[l], l,
			                                      d->ssShadowLinkProjectileInitialDelayBetweenTurrets * (float)ss->cloneDelayOrder[l % ss->cloneCount]);
		ss->shadowLinkParticleTimer = d->ssShadowLinkParticleEffectInitialDelay;
		break;
	case STEP_TICK: {
		if (ss->shadowLinkParticleTimer <= 0)
			ss->shadowLinkParticleTimer = d->ssShadowLinkParticleEffectInterval;
		ss->shadowLinkParticleTimer -= dt;
		ss->cloneExtraShootDelay = fmaxf(ss->cloneExtraShootDelay - dt, 0);
		bool allGone = true, regen = false;
		for (int i = 0; i < ss->cloneCount; i++) {
			Breakable* k = ss->clones[i];
			if (k) {
				if (k->c.obj.active && !charIsDead(&k->c))
					allGone = false;
				else if (!k->c.obj.active)
					ss->clones[i] = NULL;
			} else {
				ss->cloneRegenTimers[i] += dt;
				if (ss->cloneRegenTimers[i] >= ssShadowLinkRegenCurrent(e, s))
					regen = true;
			}
		}
		if (allGone) {
			changeState(e, s, SS_POST_SHADOW_LINK);
			break;
		}
		if (regen)
			for (int j = 0; j < ss->cloneCount; j++)
				if (!ss->clones[j] && ss->cloneRegenTimers[j] >= ssShadowLinkRegenCurrent(e, s)) {
					ss->clones[j] = ssSpawnShadowLinkClone(e, s, spots[j], j, ss->cloneExtraShootDelay);
					ss->cloneRegenTimers[j] = 0;
					ss->cloneExtraShootDelay += d->ssShadowLinkProjectileInitialDelayBetweenTurrets;
				}
		if (c->anim.finished && animIs(e, d->ssShadowLinkBarrierStartAnim))
			play(e, d->ssShadowLinkBarrierLoopAnim);
		break;
	}
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		ssDeactivateShadowLinkClones(s, true);
		ss->shadowLinkActivateCooldown = d->ssShadowLinkActivateCooldown;
		ss->mutagenDamageActive = false;
		break;
	}
}

static void ssStatePostShadowLink(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, BD(e)->ssShadowLinkBarrierEndAnim);
		break;
	case STEP_TICK:
		if (e->c.anim.finished && animIs(e, BD(e)->ssShadowLinkBarrierEndAnim))
			ssStartStunned(e, s);
		break;
	}
}

static void ssStateGrabStart(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmorNoKO = true;
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		play(e, d->ssFaceGrabChargeStartAnim);
		SS(e)->grabCooldownTimer = sceneRandomFloat(s, "SuperShredder.StateGrabStart", d->ssGrabCooldownAfterUse.min, d->ssGrabCooldownAfterUse.max);
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, SS_GRAB_ANTIC);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		break;
	}
}

// Message 67: his grab missed (back to roaming, after his recovery)
static void ssOnMissedGrab(Enemy* e, Scene* s)
{
	changePattern(e, PATTERN_ROAM);
	changeState(e, s, SS_GRAB_ANTIC_RECOVERY);
}

static void ssStateGrabAntic(Enemy* e, Scene* s, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		c->hasArmorNoKO = true;
		c->currentAttack = ss->grabAnticAttack;
		Impulse imp = d->ssGrabDashImpulse;
		if (!e->target) {
			c->speed = (Vec3){ imp.speed * (float)charHValue(c), 0, 0 };
		} else {
			charFaceObject(c, &e->target->c.obj);
			float vx = e->target->c.obj.pos.x - pos(e).x;
			float vy = e->target->c.obj.pos.y - pos(e).y;
			float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy)); // (Vector2.Normalize)
			c->speed = (Vec3){ imp.speed * (vx * inv), imp.speed * (vy * inv), 0 };
		}
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ imp.deceleration, imp.deceleration, charGravityAccel(c) };
		play(e, d->ssFaceGrabChargeLoopAnim);
		c->hasAttackLoopTimer = false;
		break;
	}
	case STEP_TICK:
		if (ss->hasGrabbedPlayer)
			changeState(e, s, SS_GRAB);
		break;
	case STEP_POSTTICK:
		if (!(fabsf(c->speed.x) < 20.0f))
			break;
		if (e->target) {
			if (!ss->hasGrabbedPlayer) {
				ssOnMissedGrab(e, s);
				return;
			}
			break;
		}
		ssOnMissedGrab(e, s);
		return;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		break;
	}
	if (step != STEP_DESTRUCTOR || c->nextState != SS_GRAB_ANTIC_REMOTE)
		baseStateAttack(e, s, step, dt);
}

static void ssStateGrabAnticRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, BD(e)->ssFaceGrabChargeMissAnim);
		break;
	case STEP_TICK:
		if (e->c.anim.finished) {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		break;
	}
}

static void ssStateGrab(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmorNoKO = true;
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ d->ssGrabDashImpulse.deceleration * 2.0f, 0, charGravityAccel(c) };
		play(e, d->ssFaceGrabAnim);
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmorNoKO = false;
		SS(e)->hasGrabbedPlayer = false;
		break;
	}
}

// ---- ParadoxShredder (survival's final boss) ----
// A Super Shredder without his shadow link, counter clones or stun: his mutagen defect makes him invincible only while
// it lasts, then he teleports away. His standard attack chains into a three-hit combo when it lands; every few close
// range attacks he teleports instead (now and then into his lethal rift: a burst of astral bosses flying at a player).

enum { PS_COMBO_ATTACK1_GRUDGE = 42, PS_COMBO_ATTACK2, PS_COMBO_ATTACK3 };
static const char* const kLethalRiftVariants[7] = { "AstralBebop", "AstralGroundchuck", "AstralMetalhead", "AstralRatking",
	                                                "AstralRocksteady", "AstralSlash", "AstralTokka" };

// SelectCloseRangeAttack: every so many, a teleport away (often into his lethal rift); else his standard attack, or
// in reach (or for a grudge) a teleport away into his fire trail
static void psSelectCloseRangeAttack(Enemy* e, Scene* s, bool forGrudge)
{
	SuperShredderState* ss = SS(e);
	const LvlBoss* d = BD(e);
	if (ss->teleportCounter <= 0) {
		bool burst = sceneRandomDouble(s, "ParadoxShredder.SelectCloseRangeAttack") < (double)d->psTeleportBurstAttackChance;
		ssStartTeleportToRandomPosition(e, s, burst ? SS_ACTION_BURST : SS_NO_ACTION);
		return;
	}
	ss->teleportCounter--;
	if (e->target && !forGrudge) {
		// GetAttackReach(_standardAttack).OffsetExt(Position2D).InflateExt(8, 8)
		Rect r = bossAttackReach(e, B(e)->standardAttack);
		r.x += (int)pos(e).x - 8;
		r.y += (int)pos(e).y - 8;
		r.w += 16;
		r.h += 16;
		// (the target's attack slots, at that reach (r.X) from it; or the target itself)
		Player* t = (Player*)e->target;
		CombatRing* ring_ = ring(t);
		Vec3 g = playerGroundPosition(t, s);
		bool in = false;
		for (int k = 0; k < 2 && !in; k++) {
			const CombatRingSlot* sl = &ring_->slots[k == 0 ? RING_ATTACK_LEFT : RING_ATTACK_RIGHT];
			float x = g.x + (8.0f + (float)r.x) * sl->dirX; // (AttackSlot.GetPosition(observer, reach): VulnerabilityReachX 8)
			in = rectContainsPoint(r, (float)(int)x, (float)(int)g.y); // (Rectangle.Contains(Vector3.ToPoint()))
		}
		if (in || rectContainsPoint(r, (float)(int)t->c.obj.pos.x, (float)(int)t->c.obj.pos.y))
			forGrudge = true;
	}
	startAction(e, s, forGrudge ? SS_ACTION_TELEPORT_AWAY_THEN_TRAIL : ACTION_STANDARD_ATTACK);
}

// ParadoxShredder.StartGrudgeReaction / StartProximityReaction: a close range attack
static void psStartGrudgeReaction(Enemy* e, Scene* s)
{
	onStartedGrudgeReaction(e);
	bossUpdateTarget(e, s);
	psSelectCloseRangeAttack(e, s, true);
}

static void psStartProximityReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	b->reactionCooldownTimer = BD(e)->reactionCooldown; // (OnStartedProximityReaction)
	int k = sceneRandomInt(s, "ParadoxShredder.StartProximityReaction", 0, b->proximityNearbyCount - 1);
	setTarget(e, s, b->proximityNearby[k]);
	psSelectCloseRangeAttack(e, s, false);
}

// ParadoxShredder.OnAttackOutcome: one of his combo's hits landed
static void psOnAttackOutcome(Enemy* e, const AttackResult* r)
{
	SuperShredderState* ss = SS(e);
	const AttackStats* a = e->c.currentAttack;
	if (attackResultDidDamage(r) && a &&
	    (a == B(e)->standardAttack || a == ss->comboAttack1Grudge || a == ss->comboAttack2 || a == ss->comboAttack3))
		ss->comboAttackHitTarget = true;
}

// ParadoxShredder.OnAttackEnd (true: handled): a combo hit that landed goes on to the next
static bool psOnAttackEnd(Enemy* e, Scene* s)
{
	if (!SS(e)->comboAttackHitTarget)
		return false;
	if (e->c.state == HENCH_STANDARD_ATTACK) {
		changeState(e, s, PS_COMBO_ATTACK2);
		return true;
	}
	if (e->c.state == PS_COMBO_ATTACK2) {
		changeState(e, s, PS_COMBO_ATTACK3);
		return true;
	}
	return false;
}

// IsNextStateAnAttackState: from a combo hit that landed
bool enemyParadoxNextStateIsAttack(const Enemy* e)
{
	return (e->c.state == HENCH_STANDARD_ATTACK || e->c.state == PS_COMBO_ATTACK2) && e->boss->ss->comboAttackHitTarget;
}

// SelectLethalRiftProjectileVariantIndex: an astral boss, not the last one again
static int psSelectLethalRiftVariant(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	int n = 30, k = 0;
	do {
		k = sceneRandomInt(s, "ParadoxShredder.SelectLethalRiftProjectileVariantIndex", 0, 6);
	} while (--n > 0 && k == ss->previousLethalRiftVariant);
	return k;
}

// ParadoxShredder.SpawnBurstAttack: one astral boss flying at a player (anywhere if none)
static void psSpawnBurstAttack(Enemy* e, Scene* s)
{
	SuperShredderState* ss = SS(e);
	Vec3 p = pos(e);
	Player* t = ssFindRandomTarget(e, s, false);
	Vec3 dir;
	if (t) {
		float dx = t->c.obj.pos.x - p.x, dy = t->c.obj.pos.y - p.y; // (Position2D, NormalizedOrZero)
		shNormalized(&dx, &dy);
		dir = (Vec3){ dx, dy, 0 };
	} else {
		float a = (float)sceneRandomDouble(s, "ParadoxShredder.SpawnBurstAttack") * 3.14159274f * 2.0f;
		float dx = (float)cos((double)a), dy = (float)sin((double)a);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		dir = (Vec3){ dx, dy, 0 };
	}
	int k = psSelectLethalRiftVariant(e, s);
	Projectile* pr = projectileSpawn(s, &e->c.obj, ss->burstAttack, p, dir);
	if (pr) { // (SetupBurstProjectile)
		projectileSetAnim(pr, kLethalRiftVariants[k % 7]);
		ss->previousLethalRiftVariant = k;
	}
}

// BaseStateComboAttack: his standard attack and the combo after it (stopped unless the combo goes on)
static void psStateComboAttack(Enemy* e, Scene* s, int step, float dt, const AttackStats* attack)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = attack;
		b->roamer.attackReady = false;
		b->stateTimeElapsed = 0;
		SS(e)->comboAttackHitTarget = false;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		break;
	case STEP_DESTRUCTOR: {
		uint8_t n = c->nextState;
		if (n != HENCH_STANDARD_ATTACK && n != PS_COMBO_ATTACK1_GRUDGE && n != PS_COMBO_ATTACK2 && n != PS_COMBO_ATTACK3)
			stopAction(e, s);
		break;
	}
	}
	baseStateAttack(e, s, step, dt);
}

// His states over the Super Shredder's (true: handled)
static bool psRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	SuperShredderState* ss = SS(e);
	switch (st) {
	case HENCH_STANDARD_ATTACK:   psStateComboAttack(e, s, step, dt, B(e)->standardAttack); return true;
	case PS_COMBO_ATTACK1_GRUDGE: psStateComboAttack(e, s, step, dt, ss->comboAttack1Grudge); return true;
	case PS_COMBO_ATTACK2:        psStateComboAttack(e, s, step, dt, ss->comboAttack2); return true;
	case PS_COMBO_ATTACK3:        psStateComboAttack(e, s, step, dt, ss->comboAttack3); return true;
	}
	return false;
}

// Super Shredder's states and his overrides of BossHenchman's (true: handled)
static bool superShredderRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	if (SS(e)->paradox && psRunState(e, s, st, step, dt))
		return true;
	switch (st) {
	case ENEMY_IDLE:             ssStateIdle(e, s, step, dt); return true;
	case HENCH_ROAMING:          ssStateRoaming(e, s, step, dt); return true;
	case BOSS_OUTRO:             ssStateOutro(e, s, step, dt); return true;
	case SS_MUTAGEN_DEFECT:      ssStateMutagenDefect(e, s, step, dt); return true;
	case SS_STUNNED:             ssStateStunned(e, s, step, dt); return true;
	case SS_STUNNED_END:         ssStateStunnedEnd(e, s, step, dt); return true;
	case SS_FIRE_TRAIL:          ssStateFireTrail(e, s, step, dt); return true;
	case SS_SHADOW_LINK:         ssStateShadowLink(e, s, step, dt); return true;
	case SS_POST_SHADOW_LINK:    ssStatePostShadowLink(e, s, step, dt); return true;
	case SS_TELEPORT_OUT:        ssStateTeleportOut(e, s, step, dt); return true;
	case SS_TELEPORT_IN:         ssStateTeleportIn(e, s, step, dt); return true;
	case SS_BURST:               ssStateBurst(e, s, step, dt); return true;
	case SS_GRAB_START:          ssStateGrabStart(e, s, step, dt); return true;
	case SS_GRAB_ANTIC:          ssStateGrabAntic(e, s, step, dt); return true;
	case SS_GRAB_ANTIC_RECOVERY: ssStateGrabAnticRecovery(e, s, step, dt); return true;
	case SS_GRAB:                ssStateGrab(e, s, step, dt); return true;
	}
	return false;
}

// ---- For his turrets (breakable.c) and drawing ----

bool enemySuperShredderLinked(const Enemy* e)
{
	return isSuperShredder(e) && e->c.obj.active && !charIsDead(&e->c) && e->c.state == SS_SHADOW_LINK;
}
bool enemySuperShredderSparkDue(const Enemy* e) { return e->boss->ss->shadowLinkParticleTimer <= 0; }
float enemySuperShredderCloneShotDelay(const Enemy* e) { return e->boss->d->ssShadowLinkProjectileInitialDelay; }
Range enemySuperShredderCloneShotRepeat(const Enemy* e) { return e->boss->d->ssShadowLinkProjectileRepeatDelay; }
int enemySuperShredderSparkPool(const Enemy* e) { return e->boss->d->ssParticlePool; }

bool superShredderIgnores(const Enemy* e, const DamageInfo* d) { return isSuperShredder(e) && superShredderIgnoresDamage(e, d); }
void enemyPlayerDamaged(Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && isSuperShredder((Enemy*)o))
			SS((Enemy*)o)->didDamage = true;
	}
}
bool superShredderReplacesOutcome(const Enemy* e) { return isSuperShredder(e) && e->boss->ss->hasGrabbedPlayer; }
bool superShredderGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim)
{
	if (!isSuperShredder(e))
		return false;
	if (victim)
		superShredderOnSpecialGrabVictimInterrupt(e, s);
	return true;
}

// SuperShredder.Hurt(int)/HurtDirect: in his burst, the Paradox Shredder counts the damage (to break out of it)
static void ssOnHurtAmount(Enemy* e, int amount)
{
	SuperShredderState* ss = SS(e);
	if (ss->paradox && e->c.state == SS_BURST)
		ss->burstReceivedDamage += amount;
}

// HurtDirect (SuperShredder's: nothing under his mutagen)
void enemyHurtDirect(Enemy* e, int damage)
{
	if (!isSuperShredder(e)) {
		charHurtDirect(&e->c, damage);
		return;
	}
	if (damage <= 0 || !ssInvincible(e)) {
		charHurtDirect(&e->c, damage);
		ssOnHurtAmount(e, damage);
	}
}

bool enemyIsParadoxShredder(const SceneObject* o) { return o && o->kind == OBJ_ENEMY && isParadoxShredder((const Enemy*)o); }

bool enemyIsSuperShredder(const SceneObject* o) { return o && o->kind == OBJ_ENEMY && isSuperShredder((const Enemy*)o); }

bool enemyIsBlockingWithMutagen(const SceneObject* o)
{
	return o && o->kind == OBJ_ENEMY && isSuperShredder((const Enemy*)o);
}

// His trail's afterimages to draw (oldest first): SUPERSHREDDER_TRAIL_COLOR for the newest, 60% of it for the oldest
int enemySuperShredderTrailGhosts(const Enemy* e, PlayerTrailGhost* out, int max)
{
	if (!isSuperShredder(e))
		return 0;
	const SuperShredderState* ss = e->boss->ss;
	int cap = (int)(sizeof(ss->trailItems) / sizeof(ss->trailItems[0]));
	int count = 0, n = 0;
	for (int i = 0; i < ss->trailItemCount; i++)
		count += ss->trailItems[(ss->trailItemFirst + i) % cap].visible;
	static const uint8_t c[4] = { 158, 79, 255, 255 };
	for (int i = 0, k = 0; i < ss->trailItemCount && n < max; i++) {
		const __typeof__(ss->trailItems[0])* it = &ss->trailItems[(ss->trailItemFirst + i) % cap];
		if (!it->visible)
			continue;
		int idx = (int)((float)k / (float)count * 2.0f);
		idx = 1 - (idx < 0 ? 0 : idx > 1 ? 1 : idx);
		float f = idx ? 0.6f : 1.0f;
		out[n++] = (PlayerTrailGhost){ it->frame, it->x, it->y, it->flipped,
		                               { (uint8_t)(c[0] * f), (uint8_t)(c[1] * f), (uint8_t)(c[2] * f), (uint8_t)(c[3] * f) } };
		k++;
	}
	return n;
}

// His effects' layers (0: behind him, 1: in front), when showing
const Animator* enemySuperShredderLayer(const Enemy* e, int i)
{
	if (!isSuperShredder(e))
		return NULL;
	const Animator* a = i == 0 ? &e->boss->ss->bgFX : &e->boss->ss->fgFX;
	return a->set && a->visible ? a : NULL;
}
