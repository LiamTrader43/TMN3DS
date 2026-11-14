// Triceraton: a big alien soldier whose horns always hurt (a player jumping into them gets poked). From far enough it
// shoots its blaster, from farther it charges (diagonally, within its max angle) and stops past its target; it can't be
// grabbed or wall-splatted. TriceratonEnforcer: one with a shield in front (EnforcerShield: its own animator and
// vulnerability boxes, broken by enough damage or a shield breaker), turning slowly to keep it toward its target.
// Zorax (zorax.inl) carries the same shield. Teleporting only happens at survival ranks. Included at the end of
// enemy.c (after boss.inl).

enum { TRI_POKE_ATTACK = 40, TRI_CHARGE, TRI_RUN_IN_CHARGE, TRI_CHARGE_RECOVERY, TRI_SHOOT, TRI_TELEPORT_OUT, TRI_TELEPORT_WAIT,
       TRI_TELEPORT_IN };
enum { ENFORCER_SPAWN_SHIELD = 48, ENFORCER_WAIT_TO_TURN };

// EnforcerShield (its DamageTaker: HP out of MaxHP; never invulnerable from a hurt)
typedef struct EnforcerShield {
	Animator anim;
	int      hp, maxHP;
	Vec3     offset;
	bool     flipped; // (its animator's HorizontalFlipped)
} EnforcerShield;

static bool isTriceraton(const Enemy* e) { return F(e)->kind == ENEMY_TRICERATON || F(e)->kind == ENEMY_TRICERATON_ENFORCER; }
static bool isEnforcer(const Enemy* e) { return F(e)->kind == ENEMY_TRICERATON_ENFORCER; }

// ---- EnforcerShield ----

static bool shieldActive(const EnforcerShield* sh) { return sh && sh->anim.visible; }
static bool shieldIsDead(const EnforcerShield* sh) { return sh->hp <= 0; }

static void shieldPlay(EnforcerShield* sh, const char* name) { animatorSetAnim(&sh->anim, animFind(sh->anim.set, name)); }
static bool shieldAnimIs(const EnforcerShield* sh, const char* name) { return !strcmp(animatorName(&sh->anim), name); }

// EnforcerShield.Setup / Reset
static void shieldReset(EnforcerShield* sh)
{
	sh->hp = sh->maxHP;
	animatorReset(&sh->anim);
	sh->flipped = false;
	animatorStop(&sh->anim);
}

static void shieldCreate(EnforcerShield* sh)
{
	if (sh->anim.visible)
		return;
	shieldPlay(sh, "Create");
	animatorResume(&sh->anim);
	animatorReplay(&sh->anim);
	sh->hp = sh->maxHP;
}

static void shieldDestroy(EnforcerShield* sh)
{
	if (sh->anim.visible && !shieldAnimIs(sh, "Death")) {
		sh->hp = 0;
		shieldPlay(sh, "Death");
	}
}

// EnforcerShield.HurtShield: true when it breaks
static bool shieldHurt(EnforcerShield* sh, const DamageInfo* d)
{
	if (d->isShieldBreaker) {
		shieldDestroy(sh);
		return true;
	}
	if (shieldAnimIs(sh, "Create"))
		return false;
	int hp = sh->hp - (int)d->damage;
	sh->hp = hp < 0 ? 0 : hp > sh->maxHP ? sh->maxHP : hp;
	if (shieldIsDead(sh)) {
		shieldDestroy(sh);
		return true;
	}
	if (sh->anim.visible && !shieldIsDead(sh)) // (StartHitStun)
		shieldPlay(sh, "Hitstun");
	return false;
}

// Where the shield is: its owner's position (and animation offset) plus its offset, on its owner's side
static void shieldPlace(Enemy* e)
{
	EnforcerShield* sh = e->shield;
	Character* c = C(e);
	Vec3 p = { pos(e).x + c->animOffset.x + (isFacingRight(e) ? sh->offset.x : -sh->offset.x),
	           pos(e).y + c->animOffset.y + sh->offset.y, pos(e).z + c->animOffset.z + sh->offset.z };
	c->vulnAnimPos[0] = p.x; // (SetPosition: Position2D)
	c->vulnAnimPos[1] = p.y - p.z;
	c->vulnAnimFlipped = sh->flipped;
}

// EnforcerShield.Tick
static void shieldTick(Enemy* e, float dt)
{
	EnforcerShield* sh = e->shield;
	if (!sh || !sh->anim.visible)
		return;
	shieldPlace(e);
	if (sh->anim.finished) {
		if (shieldAnimIs(sh, "Create") || shieldAnimIs(sh, "Hitstun")) {
			shieldPlay(sh, "Idle");
		} else if (shieldAnimIs(sh, "Turn")) {
			shieldPlay(sh, "Idle");
			sh->flipped = e->c.obj.flipped;
		} else if (shieldAnimIs(sh, "Death")) {
			animatorStop(&sh->anim);
		}
	}
	if (sh->flipped != e->c.obj.flipped && shieldAnimIs(sh, "Idle"))
		shieldPlay(sh, "Turn");
	else if (!shieldAnimIs(sh, "Idle") && !shieldAnimIs(sh, "Turn"))
		sh->flipped = e->c.obj.flipped;
	e->c.vulnAnimFlipped = sh->flipped;
	animatorTick(&sh->anim, dt);
}

// TriceratonEnforcer.ApplyAttack / Zorax.ApplyAttack (true: blocked by the shield, from in front); a shield breaker
// breaks it and goes on
static bool shieldBlocksAttack(Enemy* e, const Character* attacker, const DamageInfo* d)
{
	EnforcerShield* sh = e->shield;
	if (!attacker || !shieldActive(sh) || shieldIsDead(sh))
		return false;
	if (d->isShieldBreaker) {
		shieldDestroy(sh);
		return false;
	}
	return (attacker->obj.pos.x < pos(e).x) == e->c.obj.flipped; // (GetFlipToTarget == HorizontalFlipped)
}

// GetVisibilityZone: with the shield's frame
static Rect shieldVisibilityZone(const Enemy* e, Rect r)
{
	const EnforcerShield* sh = e->shield;
	if (!shieldActive(sh))
		return r;
	const TanmFrame* fr = &sh->anim.set->frames[animatorFrame(&sh->anim)];
	Rect f = { fr->rectX, fr->rectY, fr->rectW, fr->rectH };
	if (sh->flipped)
		f.x = -f.w - f.x;
	f.x += (int)e->c.vulnAnimPos[0];
	f.y += (int)e->c.vulnAnimPos[1];
	return rectUnion(r, f);
}

// EnforcerShield.Render's inputs: its animator, where (ground position and height), its facing, its damage (0-1)
bool enemyShieldDraw(const Enemy* e, const Animator** anim, Vec3* p, bool* flipped, float* damage)
{
	const EnforcerShield* sh = e->shield;
	if (!shieldActive(sh))
		return false;
	const Character* c = &e->c;
	float ox = e->c.obj.flipped ? -sh->offset.x : sh->offset.x;
	*anim = &sh->anim;
	*p = (Vec3){ c->obj.pos.x + c->animOffset.x + ox, c->obj.pos.y + c->animOffset.y + sh->offset.y,
	             c->obj.pos.z + c->animOffset.z + sh->offset.z };
	*flipped = sh->flipped;
	float ratio = sh->maxHP > 0 ? (float)sh->hp / (float)sh->maxHP : 1.0f; // (HPRatio)
	*damage = (shieldAnimIs(sh, "Idle") || shieldAnimIs(sh, "Turn")) && ratio < 1 ? fminf(fmaxf(1.0f - ratio, 0), 1) : 0;
	return true;
}

void enemyInitShield(Enemy* e, const AnimSet* set)
{
	if (!set || !F(e)->shieldAnimSet[0])
		return;
	e->shield = calloc(1, sizeof(EnforcerShield));
	animatorInit(&e->shield->anim, set);
	e->shield->maxHP = F(e)->shieldHP;
	e->shield->hp = e->shield->maxHP;
	e->c.vulnAnimator = &e->shield->anim;
}

// ---- Triceraton ----

// Triceraton.Reset (after EnemySpawn's)
static void triReset(Enemy* e, Scene* s)
{
	Character* c = C(e);
	e->defaultAttack = e->meleeAttack;
	e->currentAttackReach = charGetAttackReach(c, e->defaultAttack);
	// SetupHornsAlwaysHurt
	c->currentPokeTriggerDamage = damageInfoGenerate(e->specialAttack4, &c->obj);
	c->currentPokeAttackDamage = damageInfoGenerate(e->specialAttack3, &c->obj);
	e->triWasStampedeCharge = e->triIsStampedeCharge = e->triDespawnAfterStampede = false;
	teleporterSetTimer(e, sceneRandomFloat(s, "Triceraton.Reset", 2, 3)); // (TeleportCooldownInitial)
	if (isEnforcer(e)) {
		e->triCanSpawnShield = true;
		if (e->shield)
			shieldReset(e->shield);
	}
}

static bool triNeedsToken(const Enemy* e) { return e->c.state != TRI_RUN_IN_CHARGE && e->c.state != TRI_POKE_ATTACK; }
static bool triCanProcessAttackCooldown(const Enemy* e) { return e->c.state != TRI_CHARGE && e->c.state != TRI_RUN_IN_CHARGE; }

// Character.IsJumping (a player's: its jumps, dive kicks and aerial attacks; an enemy's: jumping or falling)
static bool victimIsJumping(const SceneObject* v)
{
	if (v->kind == OBJ_PLAYER) {
		int st = ((const Character*)v)->state;
		return st == 3 || st == 4 || st == 27 || st == 28 || st == 56 || st == 57 || st == 29 || (st >= 16 && st <= 19);
	}
	if (v->kind == OBJ_ENEMY)
		return ((const Character*)v)->state == ENEMY_JUMP || ((const Character*)v)->state == ENEMY_FALL;
	return false;
}

// Triceraton.OnAttackOutcome (after Character's): a jumping victim on its horns gets poked; a poke's sparks
static void triOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r, const char* site, const char* fxPath)
{
	Character* c = C(e);
	if (r->valid && r->victim && r->result == RESULT_POKE_TRIGGERED &&
	    (c->state == ENEMY_IDLE || c->state == ENEMY_ROAMING || c->state == ENEMY_SEEKING) && victimIsJumping(r->victim)) {
		if (r->victim->kind == OBJ_PLAYER) {
			setTarget(e, s, (Player*)r->victim);
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		}
		changeState(e, s, isTriceraton(e) ? TRI_POKE_ATTACK : 33);
	}
	if (r->valid && r->victim && r->result == RESULT_POKE_HURT) {
		float y = fmaxf(r->victim->pos.y, pos(e).y);
		Rect o = r->overlap;
		o.y = (int)y - o.y - o.h;
		int x = sceneRandomInt(s, site, o.x, o.x + o.w); // (Rectangle.GetRandom)
		int z = sceneRandomInt(s, site, o.y, o.y + o.h);
		FX* fx = fxSpawn(s, fxPath, (Vec3){ (float)x, y + 0.1f, (float)z - 0.1f });
		if (fx)
			fx->obj.flipped = c->obj.flipped;
	}
}

// Triceraton.TryRangedAttack (TriceratonEnforcer's: with its shield up, just its shot, at any distance)
static bool triTryRangedAttack(Enemy* e, Scene* s)
{
	if (isEnforcer(e) && shieldActive(e->shield) && !shieldIsDead(e->shield) && e->target && e->slot) {
		if (rangeIsWithin(e->specialAttack2->depth, e->target->c.obj.pos.y - pos(e).y) && requestSlotToken(e, false)) {
			changeState(e, s, TRI_SHOOT);
			return true;
		}
		return false;
	}
	if (isReadyToAttack(e) && e->slot && e->c.obj.visibleOnScreen && e->target) {
		Vec3 p = pos(e), t = e->target->c.obj.pos;
		float d = dist2(p.x, p.y, t.x, t.y);
		float shootMin = F(e)->shootMinimumDistance * F(e)->shootMinimumDistance;
		float chargeMin = F(e)->chargeMinimumDistance * F(e)->chargeMinimumDistance;
		if (rangeIsWithin(e->specialAttack2->depth, t.y - p.y) && d > shootMin && requestSlotToken(e, false)) {
			changeState(e, s, TRI_SHOOT);
			return true;
		}
		if (d > chargeMin && requestSlotToken(e, false)) {
			changeState(e, s, TRI_CHARGE);
			return true;
		}
	}
	return false;
}

// Triceraton.DoRunInCharge: straight into its charge, then EnemySpawn's (placed off screen, shown)
static void triDoRunInCharge(Enemy* e, Scene* s)
{
	changeState(e, s, TRI_RUN_IN_CHARGE);
	repositionForRunIn(e, s);
	charSetBodyEnabled(&e->c, s, true);
	e->c.anim.visible = true;
	e->c.shadowVisible = true;
}

// Triceraton.StampedeCharge (Zorax's stampede): charging across, armored; not part of the fight, it leaves once off
// the screen again
void enemyTriceratonStampedeCharge(Enemy* e, Scene* s, bool isActiveEncounter)
{
	e->triWasStampedeCharge = true;
	e->triIsStampedeCharge = true;
	e->triDespawnAfterStampede = !isActiveEncounter;
	spawnSetState(e, s, SPAWN_COMBAT);
	changeState(e, s, TRI_CHARGE);
}

// Triceraton.Tick (after EnemySpawn's): a stampeder no longer one of its boss's summons goes
static void triTick(Enemy* e, Scene* s, float dt)
{
	Character* c = C(e);
	if (e->triWasStampedeCharge && c->state != TRI_CHARGE && !isKO(e) && !isInStateKO(c) && e->creator && e->creator->boss) {
		const struct BossState* b = e->creator->boss;
		bool summoned = false;
		for (int i = 0; i < b->activeSummonCount; i++)
			if (b->activeSummons[i] == &c->obj)
				summoned = true;
		if (!summoned) {
			if (!c->obj.visibleOnScreen)
				despawn(e, s);
			else
				changeState(e, s, koStateOf(e)); // (Kill)
		}
	}
	teleporterTick(e, dt); // (Triceraton.Tick's end)
	if (isEnforcer(e)) { // TriceratonEnforcer.Tick
		shieldTick(e, dt);
		if (charIsDead(c) && shieldActive(e->shield) && !shieldIsDead(e->shield))
			shieldDestroy(e->shield);
		else if (shieldActive(e->shield) && e->teleHasTimer && e->teleTimer < 0.5f)
			e->teleTimer = 0.5f; // (its shield up: no teleport, _teleporter.SetMinimumTimer(0.5))
	}
}

static bool triCollidingWithPlayfield(Enemy* e, Scene* s)
{
	Character* c = C(e);
	Rect r = { (int)pos(e).x + c->box.x, (int)pos(e).y + c->box.y, c->box.w, c->box.h }; // (GetCollisionAtWorldPos)
	return sceneRectCollidesWithPlayfieldEx(s, r, 0xFFFF, true);
}

// Triceraton.StartCharge
static void triStartCharge(Enemy* e, Scene* s, bool fromOutsideScreen)
{
	Character* c = C(e);
	c->currentAttack = e->specialAttack;
	c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	startAttack(e, s);
	c->hasAttackLoopTimer = false;
	if (fromOutsideScreen) {
		c->collideWithNoTiles = true;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
	}
	e->triChargeEnteredScreen = isFullyOnScreen(e, s);
}

static void triStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->affectedByPassiveSpeed = false;
		triStartCharge(e, s, e->triIsStampedeCharge);
		if (e->triIsStampedeCharge)
			c->hasArmor = true;
		else
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		if (c->anim.finished && animIs(e, c->currentAttack->anim)) {
			Player* t = e->target;
			if (!e->triIsStampedeCharge && (!t || (t->c.obj.pos.x == pos(e).x && t->c.obj.pos.y == pos(e).y))) {
				changeState(e, s, TRI_CHARGE_RECOVERY);
				break;
			}
			charFaceObject(c, t ? &t->c.obj : NULL);
			float vx = isFacingRight(e) ? 1.0f : -1.0f, vy = 0;
			if (!e->triIsStampedeCharge) {
				vx = t->c.obj.pos.x - pos(e).x;
				vy = t->c.obj.pos.y - pos(e).y;
				normalize(&vx, &vy);
				const float pi = 3.14159265358979323846f;
				float a = vec2Angle(vx, vy);
				float m = pi / 180.0f * F(e)->triChargeMaxAngle;
				if (isFacingRight(e)) {
					if (a > m && a < pi)
						a = m;
					else if (a < pi * 2.0f - m && a > pi)
						a = pi * 2.0f - m;
				} else {
					a = parisClamp(a, pi - m, pi + m);
				}
				vec2FromAngle(a, &vx, &vy);
			}
			float sp = c->cls->runSpeed;
			c->speed = (Vec3){ sp * vx, sp * vy, 0 };
			c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		}
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (e->triIsStampedeCharge && !e->triDespawnAfterStampede && c->collideWithNoTiles && isFullyOnScreen(e, s) &&
		    !triCollidingWithPlayfield(e, s))
			c->collideWithNoTiles = false;
		if (isFullyOnScreen(e, s)) {
			e->triChargeEnteredScreen = true;
			if (!e->triDespawnAfterStampede && !(c->collisionMask & COL_CAMERA))
				c->collisionMask |= COL_CAMERA;
		}
		Player* t = e->target;
		if (c->localTimer == 0 && ((!t && !e->triIsStampedeCharge) || (t && !charIsFacing(c, &t->c.obj))))
			c->localTimer = F(e)->chargeStopDelay;
		if (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c) || c->col.camera.x != 0)
			c->localTimer = dt;
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0 && !e->triDespawnAfterStampede) {
				changeState(e, s, TRI_CHARGE_RECOVERY);
				break;
			}
		}
		if (e->triDespawnAfterStampede && e->triChargeEnteredScreen && !c->obj.visibleOnScreen)
			despawn(e, s);
		break;
	}
	case STEP_DESTRUCTOR:
		c->canBeMovedByClientAttack = true;
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		c->hasArmor = false;
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			c->collisionMask |= COL_CAMERA;
		c->cvt->stopAttack(c, s, false);
		e->triIsStampedeCharge = false;
		e->triDespawnAfterStampede = false;
		break;
	}
}

static void triStateRunInCharge(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		triStartCharge(e, s, true);
		c->affectedByPassiveSpeed = false;
		play(e, c->currentAttack->animLoop);
		break;
	case STEP_TICK: {
		float sp = c->cls->runSpeed * (float)charHValue(c);
		c->speed = (Vec3){ sp, 0, 0 };
		c->maxSpeed = (Vec3){ c->speed.x, c->speed.y, charGravityMax(c) };
		charUpdateAttack(c, s, dt, HOMING_NORMAL);
		if (c->collideWithNoTiles && isFullyOnScreen(e, s) && !triCollidingWithPlayfield(e, s))
			c->collideWithNoTiles = false;
		if (isFullyOnScreen(e, s)) {
			e->triChargeEnteredScreen = true;
			if (!(c->collisionMask & COL_CAMERA))
				c->collisionMask |= COL_CAMERA;
		}
		if (charHasCollidedWithPlayfieldOnX(c) || charHasCollidedWithPlayfieldOnY(c) || c->col.camera.x != 0)
			changeState(e, s, TRI_CHARGE_RECOVERY);
		break;
	}
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = canBeAffectedByPassiveSpeed(e);
		if (!gSurvival)
			c->collisionMask &= (uint16_t)~COL_CAMERA;
		else
			c->collisionMask |= COL_CAMERA;
		c->cvt->stopAttack(c, s, false);
		break;
	}
}

static void triStateChargeRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Chargestop");
		if (c->col.camera.x != 0)
			c->speed = (Vec3){ 0, 0, 0 };
		c->maxSpeed = (Vec3){ 0, 0, 0 };
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void triStatePokeAttack(Enemy* e, Scene* s, int step, float dt)
{
	if (step == STEP_CONSTRUCTOR) {
		e->c.currentAttack = e->specialAttack3;
		damageInfoRefresh(&e->c.currentPokeAttackDamage, false);
	}
	baseStateAttack(e, s, step, dt);
}

static void triStateShoot(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		c->currentAttack = e->specialAttack2;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, c->currentAttack->animLoop) * (float)F(e)->shootRepeatCount[s->difficulty];
	}
	baseStateAttack(e, s, step, dt);
}

// TriceratonEnforcer: its shield first, then turning to face its target slowly (true: it went into either)
static bool enforcerBeforeIdleOrSeeking(Enemy* e, Scene* s)
{
	if (e->triCanSpawnShield) {
		changeState(e, s, ENFORCER_SPAWN_SHIELD);
		return true;
	}
	if (canFaceTarget(e) && fabsf(e->target->c.obj.pos.x - pos(e).x) >= 8 &&
	    (e->target->c.obj.pos.x < pos(e).x) != e->c.obj.flipped) {
		changeState(e, s, ENFORCER_WAIT_TO_TURN);
		return true;
	}
	return false;
}

static void enforcerStateSpawnShield(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "Shieldcreate");
		shieldCreate(e->shield);
		e->triCanSpawnShield = false;
		e->currentAttackReach = (Rect){ 0, 0, (int)F(e)->shieldShootDistance, 1 };
		break;
	case STEP_TICK:
		if (e->c.anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

// StateWaitToTurn (TriceratonEnforcer's and Zorax's): a moment, then the turn round
static void stateWaitToTurn(Enemy* e, Scene* s, int step, float dt, float duration)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		play(e, getIdleAnim(c));
		c->localTimer = duration;
		break;
	case STEP_TICK: {
		if (!e->target) {
			changeState(e, s, ENEMY_IDLE);
			break;
		}
		bool flip = e->target->c.obj.pos.x < pos(e).x;
		c->localTimer -= dt;
		bool timeUp = c->localTimer <= 0;
		if (timeUp && flip != c->obj.flipped) {
			charTurnToFacePosition(c, e->target->c.obj.pos);
			charSetAnimationSpeed(c, 1);
		} else if (!c->turningAround && flip == c->obj.flipped) {
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	}
	}
}

// Triceraton's states and overrides of EnemySpawn's (true: handled)
static bool triRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
	case ENEMY_SEEKING:
		if (step == STEP_TICK && isEnforcer(e) && enforcerBeforeIdleOrSeeking(e, s))
			return true;
		if (st == ENEMY_IDLE)
			stateIdle(e, s, step, dt);
		else
			stateSeeking(e, s, step, dt);
		// (its ranged attack, else CheckSurvivalBehaviors: its teleport)
		if (step == STEP_TICK && (c->stateChanged || !triTryRangedAttack(e, s)))
			teleporterCheck(e, s, TRI_TELEPORT_OUT);
		return true;
	case ENEMY_ROAMING: // (Triceraton.StateRoaming: CheckSurvivalBehaviors first, then EnemySpawn's)
		if (step == STEP_TICK)
			teleporterCheck(e, s, TRI_TELEPORT_OUT);
		return false;
	case TRI_TELEPORT_OUT: // (its spawn animation played backwards)
		teleporterStateOut(e, step, "Spawnteleport", true);
		if (step == STEP_TICK && e->teleOutDone)
			changeState(e, s, TRI_TELEPORT_WAIT);
		return true;
	case TRI_TELEPORT_WAIT:
		teleporterStateWait(e, step, dt);
		if (step == STEP_TICK && e->teleWaitDone)
			changeState(e, s, TRI_TELEPORT_IN);
		return true;
	case TRI_TELEPORT_IN:
		teleporterStateIn(e, s, step, "Teleportin", "Spawnteleport");
		if (step == STEP_CONSTRUCTOR) {
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		} else if (step == STEP_TICK) {
			if (c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
		} else if (step == STEP_DESTRUCTOR) {
			applyInitialAttackCooldown(e, s);
			teleporterSetTimer(e, sceneRandomFloat(s, "Triceraton.StateTeleportIn", 3, 4)); // (TeleportCooldown)
		}
		return true;
	case ENEMY_GET_UP:
		stateGetUp(e, s, step, dt);
		if (step == STEP_CONSTRUCTOR)
			c->hasArmor = true;
		else if (step == STEP_DESTRUCTOR)
			c->hasArmor = false;
		return true;
	case TRI_POKE_ATTACK:     triStatePokeAttack(e, s, step, dt); return true;
	case TRI_CHARGE:          triStateCharge(e, s, step, dt); return true;
	case TRI_RUN_IN_CHARGE:   triStateRunInCharge(e, s, step, dt); return true;
	case TRI_CHARGE_RECOVERY: triStateChargeRecovery(e, s, step, dt); return true;
	case TRI_SHOOT:           triStateShoot(e, s, step, dt); return true;
	case ENFORCER_SPAWN_SHIELD:
		if (!isEnforcer(e))
			return false;
		enforcerStateSpawnShield(e, s, step, dt);
		return true;
	case ENFORCER_WAIT_TO_TURN:
		if (!isEnforcer(e))
			return false;
		stateWaitToTurn(e, s, step, dt, F(e)->waitToTurnDuration);
		return true;
	}
	return false;
}

// TriceratonEnforcer.OnAttackBlock (after Character's): a blow on its shield; broken, its reach is its melee's again
static void enforcerOnAttackBlock(Enemy* e, const AttackResult* r)
{
	if (e->shield && shieldHurt(e->shield, &r->damage))
		e->currentAttackReach = charGetAttackReach(&e->c, e->defaultAttack);
}
