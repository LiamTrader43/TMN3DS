// Tempestra (the arcade boss: a zap ring around her, then she turns virtual, out of reach, and brings in Tokka and
// Rahzar until they're down), Tokka (a slash, a spinning shell that bounces off the walls) and Rahzar (a kick, a burp
// cloud). Tokka and Rahzar each come back, reset, whenever she brings them in. Included at the end of enemy.c (after
// boss.inl).

// Their FSM states (after BossHenchman's)
enum { TOKKA_BIRTH = 28, TOKKA_SMELLY_STUN, TOKKA_CHARGE_END };
enum { RAHZAR_BIRTH = 28, RAHZAR_BURP };
enum { TEMPESTRA_ZAP_ANTIC = 28, TEMPESTRA_ZAP, TEMPESTRA_ZAP_END, TEMPESTRA_TURN_VIRTUAL, TEMPESTRA_SUMMON_ANTIC,
       TEMPESTRA_SUMMON, TEMPESTRA_SUMMON_END, TEMPESTRA_TURN_NON_VIRTUAL };
#define RAHZAR_ACTION_BURP 4
#define TEMPESTRA_HIT_GRACE_PERIOD 1.0f // Tempestra.CHARACTER_HIT_GRACE_PERIOD

static bool isTokka(const Enemy* e) { return F(e)->kind == ENEMY_TOKKA; }
static bool isRahzar(const Enemy* e) { return F(e)->kind == ENEMY_RAHZAR; }
static bool isTempestra(const Enemy* e) { return F(e)->kind == ENEMY_TEMPESTRA; }
static bool isTempestraBoss(const Enemy* e) { return isTokka(e) || isRahzar(e) || isTempestra(e); }

// IsBossDeathCounted: not the henchmen's (outside survival)
static bool isShredderClone(const Enemy* e);
// (Tokka's and Rahzar's: only in survival, where they're bosses of their own; a Shredder clone's: not)
static bool isBossDeathCounted(const Enemy* e) { return (gSurvival || (!isTokka(e) && !isRahzar(e))) && !isShredderClone(e); }

static Enemy* tempestraHenchman(Scene* s, int levelIndex)
{
	SceneObject* o = levelIndex >= 0 ? sceneLevelObject(s, levelIndex) : NULL;
	return o && o->kind == OBJ_ENEMY ? (Enemy*)o : NULL;
}

// Tempestra.SwitchVirtual (its idle and walk animations: GetIdleAnim / GetWalkAnim)
static void tempestraSwitchVirtual(Enemy* e) { B(e)->isInVirtualMode = !B(e)->isInVirtualMode; }
static const char* tempestraIdleAnim(const Enemy* e) { return e->boss->isInVirtualMode ? "Idlevirtual" : "Idle"; }

// The henchmen's and Tempestra's parts of Reset (after Boss's and BossHenchman's)
static void tempestraBossReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (isTokka(e)) {
		b->chargeFaceUp = false;
		b->chargeDelayTimer = BD(e)->roamTimeBeforeSpinningShell;
		b->chargeTimer = 0;
		b->smellyStunTimer = 0;
		charSetState(c, s, TOKKA_BIRTH);
	} else if (isRahzar(e)) {
		b->burpDelayTimer = 0;
		charSetState(c, s, RAHZAR_BIRTH);
	} else if (isTempestra(e)) {
		b->isInVirtualMode = true;
		tempestraSwitchVirtual(e);
		b->zapTimer = 0;
		b->zapRingFX = NULL;
		b->zapDamage.valid = false;
		b->zapVictimCount = 0;
		b->roamer.retargetPlayerTimer = FLT_MAX; // DisableRoamingTargetPlayer, Slot, Position
		b->roamer.retargetSlotTimer = FLT_MAX;
		b->roamer.retargetPositionTimer = FLT_MAX;
	}
}

// Tempestra.Tick (after the rest): somewhere new to pace to when it has none, and always facing its target
static void tempestraTick(Enemy* e, Scene* s)
{
	Character* c = C(e);
	if (!e->hasSeekDestination) {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		Rect a = rectOffset(BD(e)->roamPacingArea, (int)cx, (int)cy);
		float x = (float)sceneRandomInt(s, "Tempestra.Tick", a.x, a.x + a.w);
		float y = (float)sceneRandomInt(s, "Tempestra.Tick", a.y, a.y + a.h);
		setSeekDestination(e, true, x, y);
	}
	if (c->state != ENEMY_KO && e->target)
		charFaceObject(c, &e->target->c.obj); // Face(Target)
}

// Tempestra.SummonGoons: Tokka above the first threshold, Rahzar above the second, both below; back where they
// started
static void tempestraSummonGoons(Enemy* e, Scene* s)
{
	const LvlBoss* d = BD(e);
	Enemy* tokka = tempestraHenchman(s, d->tokkaInstance), *rahzar = tempestraHenchman(s, d->rahzarInstance);
	float r = hpRatio(e);
	if (r >= d->goonsHPRatioThreshold1) {
		if (tokka)
			sceneSetActive(s, &tokka->c.obj, true);
	} else if (r >= d->goonsHPRatioThreshold2) {
		if (rahzar)
			sceneSetActive(s, &rahzar->c.obj, true);
	} else {
		if (tokka)
			sceneSetActive(s, &tokka->c.obj, true);
		if (rahzar)
			sceneSetActive(s, &rahzar->c.obj, true);
	}
	if (tokka && tokka->c.obj.active) {
		charSetPosition(&tokka->c, tokka->c.obj.initialPos);
		sceneInvalidate(s, &tokka->c.obj);
	}
	if (rahzar && rahzar->c.obj.active) {
		charSetPosition(&rahzar->c, rahzar->c.obj.initialPos);
		sceneInvalidate(s, &rahzar->c.obj);
	}
}

// Tokka.OnChargeHitWall: it turns about and keeps spinning
static void tokkaOnChargeHitWall(Enemy* e)
{
	Character* c = C(e);
	charSetFlipped(c, !c->obj.flipped);
	c->maxSpeed = (Vec3){ c->maxSpeed.x * -1.0f, c->maxSpeed.y * 1.0f, c->maxSpeed.z * 0.0f };
	c->speed = (Vec3){ c->speed.x * (0.0f - BD(e)->bullChargeTurnSpeedFactor[0]), c->speed.y * 1.0f, c->speed.z * 0.0f };
}

// Tokka's and Rahzar's StateBirth: their intro animation, unhurtable; done, at full health
static void henchmanStateBirth(Enemy* e, Scene* s, int step)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, gSurvival ? c->cls->idleAnim : "Intro"); // (survival: idle, till the arena)
		c->canBeHurt = false;
		break;
	case STEP_TICK:
		if (gSurvival) {
			if (c->anim.finished && !animIs(e, c->cls->idleAnim))
				play(e, c->cls->idleAnim);
			if (survivalIsInArena(gSurvival))
				changeState(e, s, ENEMY_IDLE);
		} else if (c->anim.finished) {
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		// ComputeBossMaxHP (once), then Revive
		if (!b->hasComputedMaxHP) {
			computeBossMaxHP(e, s);
			b->hasComputedMaxHP = true;
		}
		charRevive(c);
		if (gSurvival) { // (survival: the boss bar starts now, message 80)
			b->hudStarted = true;
			sceneBroadcast(s, &e->c.obj, MSG_BOSS_STARTED, &e->c.obj);
		}
		c->canBeHurt = true;
		break;
	}
}

// Tokka's and Rahzar's StateRoaming (after BossHenchman's): their special every so often
static void henchmanStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	henchStateRoaming(e, s, step, dt);
	switch (step) {
	case STEP_TICK:
		if (c->stateChanged)
			break;
		if (isTokka(e)) {
			b->chargeDelayTimer -= dt;
			if (b->chargeDelayTimer < 0) {
				b->chargeDelayTimer = BD(e)->roamTimeBeforeSpinningShell;
				startAction(e, s, ACTION_CHARGE);
			}
		} else {
			b->burpDelayTimer -= dt;
			if (b->burpDelayTimer < 0) {
				b->burpDelayTimer = BD(e)->roamTimeBeforeBurp;
				startAction(e, s, RAHZAR_ACTION_BURP);
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		break;
	}
}

// Tokka's and Rahzar's StateKO (after Boss's): unless the VR death is off, once the knockout is over they're reset and
// put away (until Tempestra brings them in again)
static void henchmanStateKO(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	bossStateKO(e, s, step, dt);
	if (BD(e)->disableVRDeath)
		return;
	switch (step) {
	case STEP_CONSTRUCTOR:
		scenePlaySound(s, BD(e)->koVOSound);
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			enemyReset(&c->obj, s);
			sceneSetActive(s, &c->obj, false);
			b->deathWaitTimer = BD(e)->bossPostDeathWaitDuration;
		}
		break;
	}
}

static void tokkaStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	henchStateCharge(e, s, step, dt);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		charSetFlipped(c, cy < pos(e).x); // (as the game has it: the center's Y against its X)
		b->chargeFaceUp = cy < pos(e).y;
		b->chargeTimer = 0;
		c->wasStateInterrupted = true;
		break;
	}
	case STEP_TICK:
		b->chargeTimer += dt;
		if (d->chargeImpactAnim[0] && animIs(e, d->chargeImpactAnim) && c->anim.finished) {
			charSetFlipped(c, !c->obj.flipped);
			animatorSetAnim(&c->anim, animFind(c->anim.set, c->currentAttack->animLoop)); // (CurrentAnimationName)
		}
		if (charHasCollidedWithPlayfieldOnY(c) && c->attackState == ATTACK_STATE_DELIVERY) {
			c->maxSpeed = (Vec3){ c->maxSpeed.x * 1.0f, c->maxSpeed.y * -1.0f, c->maxSpeed.z * 0.0f };
			c->speed = (Vec3){ c->speed.x * 1.0f, c->speed.y * (0.0f - d->bullChargeTurnSpeedFactor[1]), c->speed.z * 0.0f };
			b->chargeFaceUp = !b->chargeFaceUp;
		}
		if (c->attackState == ATTACK_STATE_DELIVERY && b->chargeTimer >= d->bullChargeDuration) {
			c->wasStateInterrupted = false;
			changeState(e, s, TOKKA_CHARGE_END);
		}
		break;
	case STEP_DESTRUCTOR:
		if (c->wasStateInterrupted)
			stopAction(e, s);
		break;
	}
}

static bool tokkaRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (st) {
	case TOKKA_BIRTH:
		henchmanStateBirth(e, s, step);
		return true;
	case HENCH_ROAMING:
		henchmanStateRoaming(e, s, step, dt);
		return true;
	case HENCH_CHARGE:
		tokkaStateCharge(e, s, step, dt);
		return true;
	case ENEMY_KO:
		henchmanStateKO(e, s, step, dt);
		return true;
	case TOKKA_SMELLY_STUN: // (Rahzar's burp got it)
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			play(e, "Smellystun");
			b->smellyStunTimer = BD(e)->smellyStunDuration;
			break;
		case STEP_TICK:
			b->smellyStunTimer -= dt;
			if (b->smellyStunTimer <= 0)
				changeState(e, s, ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			stopAction(e, s);
			break;
		}
		return true;
	case TOKKA_CHARGE_END:
		switch (step) {
		case STEP_CONSTRUCTOR:
			animatorSetAnim(&c->anim, animFind(c->anim.set, "Spinningshellend")); // (CurrentAnimationName)
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->cvt->onAttackRecoveryStart(c, s);
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
			break;
		case STEP_DESTRUCTOR:
			stopAction(e, s);
			break;
		}
		return true;
	}
	return false;
}

static bool rahzarRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (st) {
	case RAHZAR_BIRTH:
		henchmanStateBirth(e, s, step);
		return true;
	case HENCH_ROAMING:
		henchmanStateRoaming(e, s, step, dt);
		return true;
	case ENEMY_KO:
		henchmanStateKO(e, s, step, dt);
		return true;
	case RAHZAR_BURP:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = b->blastAttack; // (its burp)
			c->hasAttackLoopTimer = true;
			c->attackLoopTimer = animDurationByName(e, b->blastAttack->animLoop);
			bossSetAnimationSpeed(e, enragedFactor(e));
			break;
		case STEP_TICK:
			bossSetAnimationSpeed(e, enragedFactor(e));
			break;
		case STEP_DESTRUCTOR:
			bossSetAnimationSpeed(e, 1);
			stopAction(e, s);
			break;
		}
		baseStateAttack(e, s, step, dt);
		return true;
	}
	return false;
}

static void tempestraStateZap(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->hasArmor = true;
		play(e, "Zaploopeffect");
		b->zapRingFX = BD(e)->zapRingFXPath[0] ? fxSpawn(s, BD(e)->zapRingFXPath, pos(e)) : NULL;
		b->zapDamage.valid = false;
		if (b->blastAttack) {
			b->zapDamage = damageInfoGenerate(b->blastAttack, &c->obj);
			b->zapDamage.attackId = INT32_MIN;
		}
		b->zapVictimCount = 0;
		break;
	case STEP_TICK: {
		for (int i = b->zapVictimCount - 1; i >= 0; i--) {
			b->zapVictimTimers[i] -= dt;
			if (b->zapVictimTimers[i] <= 0) {
				memmove(&b->zapVictims[i], &b->zapVictims[i + 1], (size_t)(b->zapVictimCount - i - 1) * sizeof(b->zapVictims[0]));
				memmove(&b->zapVictimTimers[i], &b->zapVictimTimers[i + 1],
				        (size_t)(b->zapVictimCount - i - 1) * sizeof(b->zapVictimTimers[0]));
				b->zapVictimCount--;
			}
		}
		SceneObject* hit[TEMPESTRA_MAX_ZAP_VICTIMS];
		int n = charExplodeOnCharactersEx(s, &c->obj, b->blastAttack, pos(e), BD(e)->zapRingRadius, ATTACK_TARGET_PLAYERS,
		                                  (const SceneObject* const*)b->zapVictims, b->zapVictimCount,
		                                  b->zapDamage.valid ? &b->zapDamage : NULL, hit, TEMPESTRA_MAX_ZAP_VICTIMS);
		for (int i = 0; i < n && b->zapVictimCount < TEMPESTRA_MAX_ZAP_VICTIMS; i++) {
			b->zapVictims[b->zapVictimCount] = hit[i];
			b->zapVictimTimers[b->zapVictimCount++] = TEMPESTRA_HIT_GRACE_PERIOD;
		}
		if (c->anim.finished)
			changeState(e, s, TEMPESTRA_ZAP_END);
		break;
	}
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		b->zapDamage.valid = false;
		break;
	}
}

static bool tempestraRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
		bossStateIdle(e, s, step, dt);
		if (step == STEP_TICK && !c->stateChanged) {
			changePattern(e, PATTERN_ROAM);
			changeState(e, s, HENCH_ROAMING);
		}
		return true;
	case HENCH_ROAMING:
		henchStateRoaming(e, s, step, dt);
		switch (step) {
		case STEP_CONSTRUCTOR:
			b->zapTimer = BD(e)->timeBeforeZap;
			c->canBeHurt = !b->isInVirtualMode;
			break;
		case STEP_TICK: {
			if (c->stateChanged)
				break;
			b->zapTimer -= dt;
			Enemy* tokka = tempestraHenchman(s, BD(e)->tokkaInstance), *rahzar = tempestraHenchman(s, BD(e)->rahzarInstance);
			if (b->zapTimer < 0 && !b->isInVirtualMode)
				changeState(e, s, TEMPESTRA_ZAP_ANTIC);
			else if (b->isInVirtualMode && tokka && !tokka->c.obj.active && rahzar && !rahzar->c.obj.active)
				changeState(e, s, TEMPESTRA_TURN_NON_VIRTUAL);
			break;
		}
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			c->canBeHurt = true;
			break;
		}
		return true;
	case ENEMY_KO:
		bossStateKO(e, s, step, dt);
		switch (step) {
		case STEP_CONSTRUCTOR:
			if (b->zapRingFX)
				fxPlay(b->zapRingFX, "Zapringend");
			break;
		case STEP_TICK:
			if (b->zapRingFX && b->zapRingFX->anim.finished) {
				fxStopFX(b->zapRingFX);
				b->zapRingFX = NULL;
			}
			break;
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_ZAP_ANTIC:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->hasArmor = true;
			play(e, "Zapantic");
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, TEMPESTRA_ZAP);
			break;
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_ZAP:
		tempestraStateZap(e, s, step, dt);
		return true;
	case TEMPESTRA_ZAP_END:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = true;
			play(e, "Zapend");
			if (b->zapRingFX)
				fxPlay(b->zapRingFX, "Zapringend");
			break;
		case STEP_TICK:
			if (c->anim.finished)
				play(e, "Idle");
			if ((c->anim.finished || animIs(e, "Idle")) && (!b->zapRingFX || b->zapRingFX->anim.finished)) {
				b->grudgeHitReceivedCount = 0;
				changeState(e, s, TEMPESTRA_TURN_VIRTUAL);
			}
			break;
		case STEP_DESTRUCTOR:
			if (b->zapRingFX)
				fxStopFX(b->zapRingFX);
			b->zapRingFX = NULL;
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_TURN_VIRTUAL:
		switch (step) {
		case STEP_CONSTRUCTOR:
			if (b->zapRingFX)
				fxStopFX(b->zapRingFX);
			b->zapRingFX = NULL;
			c->hasArmor = true;
			play(e, "TurnVirtual");
			break;
		case STEP_TICK:
			if (c->anim.finished) {
				c->canBeHurt = false;
				changeState(e, s, TEMPESTRA_SUMMON_ANTIC);
			}
			break;
		case STEP_DESTRUCTOR:
			b->isInVirtualMode = false;
			tempestraSwitchVirtual(e);
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_SUMMON_ANTIC:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = true;
			play(e, "SummonAntic");
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, TEMPESTRA_SUMMON);
			break;
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_SUMMON:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = true;
			play(e, "Summonloop");
			tempestraSummonGoons(e, s);
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, TEMPESTRA_SUMMON_END);
			break;
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_SUMMON_END:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->hasArmor = true;
			play(e, "Summonend");
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, HENCH_ROAMING);
			break;
		case STEP_DESTRUCTOR:
			c->hasArmor = false;
			break;
		}
		return true;
	case TEMPESTRA_TURN_NON_VIRTUAL:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->speed = (Vec3){ 0, 0, 0 };
			c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
			c->hasArmor = true;
			play(e, "Turnnormal");
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, HENCH_ROAMING);
			break;
		case STEP_DESTRUCTOR:
			b->isInVirtualMode = true;
			tempestraSwitchVirtual(e);
			c->hasArmor = false;
			c->canBeHurt = true;
			stopAction(e, s);
			break;
		}
		return true;
	}
	return false;
}

static bool tempestraBossRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	if (isTokka(e))
		return tokkaRunState(e, s, st, step, dt);
	if (isRahzar(e))
		return rahzarRunState(e, s, st, step, dt);
	return tempestraRunState(e, s, st, step, dt);
}

// BossDeathStateStaggering: the henchmen's (unless their VR death is off) is over at once; Tempestra's plays her
// knockout where she stands (no fall)
static bool tempestraDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (st != BOSS_DEATH_STAGGERING)
		return false;
	if (isTokka(e) || isRahzar(e)) {
		if (BD(e)->disableVRDeath)
			return false;
		if (step == STEP_TICK)
			bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		return true;
	}
	switch (step) {
	case STEP_CONSTRUCTOR:
		scenePlaySound(s, BD(e)->bossDeathStaggerStartSound);
		play(e, F(e)->hitstunAnim);
		charStartShake(c, BD(e)->bossDeathShakeDuration, BD(e)->bossDeathShakeFrequency, BD(e)->bossDeathShakeAmplitude);
		b->deathShakeTimer = BD(e)->bossDeathShakeDuration;
		break;
	case STEP_TICK:
		b->deathShakeTimer -= dt;
		if (b->deathShakeTimer <= 0 && !animIs(e, "Ko")) {
			scenePlaySound(s, BD(e)->koVOSound);
			play(e, "Ko");
		} else if (animIs(e, "Ko") && c->anim.finished) {
			charStopAnimation(c);
			c->shadowVisible = false;
			bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopShake(c);
		break;
	}
	return true;
}

// Tokka.ProcessAttackResult: Rahzar's burp stuns it (unless it's spinning); Rahzar.ProcessAttackResult: Tokka's
// spinning shell only knocks it down. (true: handled instead of the rest)
static bool tempestraBossProcessAttackResult(Enemy* e, Scene* s, const AttackResult* r)
{
	const AttackStats* a = r->damage.valid ? r->damage.attack : NULL;
	if (!a)
		return false;
	if (isTokka(e) && !strcmp(a->name, "RahzarBurpProjectile") && e->c.state != HENCH_CHARGE) {
		changeState(e, s, TOKKA_SMELLY_STUN);
		return true;
	}
	if (isRahzar(e) && !strcmp(a->name, "TokkaSpinningShell")) {
		e->c.hp += (int)r->damage.damage;
		changeState(e, s, ENEMY_KNOCKDOWN_FALL);
		return true;
	}
	return false;
}

// Tokka's and Tempestra's ShouldIgnoreAttack additions: Rahzar's burp (Tokka's only while spinning)
bool enemyTempestraBossIgnoresDamage(const Enemy* e, const DamageInfo* d)
{
	if (!e->boss || !d->attack || strcmp(d->attack->name, "RahzarBurpProjectile") != 0)
		return false;
	return isTempestra(e) || (isTokka(e) && e->c.state == HENCH_CHARGE);
}
