// Chrome Dome: the thirteenth stage's boss (a BossHenchman). His standard attack fires from his hand; his special is a
// volley of missiles that fly off the top of the screen and come down on a player and around him. His super special
// is the first-person attack: he jumps at the screen, the screen fades, and the players fight his summoned Foot under
// his helmet's view while his fist punches at them; a tossed summon (or the barrel he drops after a few waves) hitting
// his visor hurts him, and he falls back out, his wings vulnerable a while. His body is a shield (BodyShieldBox); his
// wings are his weak spots. Included at the end of enemy.c (after traag.inl).

enum { CD_FP_INTRO = 28, CD_FP_INTRO_FADE_OUT, CD_FP_FADE_IN, CD_FP_ATTACK, CD_FP_HURT, CD_FP_FADE_OUT,
       CD_FP_FADE_OUT_TIME_OUT, CD_FP_OUTRO_FADE_IN, CD_FP_OUTRO, CD_FP_RECOVERY, CD_FP_VULNERABLE };
enum { CD_ACTION_HAND_FIRE = 4, CD_ACTION_MISSILE_LAUNCH, CD_ACTION_FIRST_PERSON_ATTACK };
#define CD_MAX_TOSSED 16

typedef struct ChromeDomeState {
	const AttackStats* missileLaunchAttack, *punchAttack;
	float              missileLaunchDelayTimer;
	int                missileLaunchCount;
	// The first-person attack: his fist (an animator of his own set, its attack boxes his while it shows), his
	// helmet's view and its UI over it (the POV set's)
	Animator           punch, hud, hudOverlay;
	bool               hasHUD, punchFlipped;
	bool               toVisible, toPunch;
	float              punchOffset[2], punchIntermediateOffset[2], punchDesiredOffset[2], punchOffsetTimer;
	float              hudOffset[2];       // (_desiredFirstPersonHUDOffset, _currentFirstPersonHUDOffset: the same)
	float              punchPos[2];        // (the fist's position: its Render places it on the camera)
	float              vulnerableTimer;
	bool               wasTimeOut;
	int                summonedWavesForBarrel;
	SceneObject*       barrel;
	Enemy*             tossed[CD_MAX_TOSSED];
	int                tossedCount;
} ChromeDomeState;

static bool isChromeDome(const Enemy* e) { return e->boss && e->boss->cd; }
static ChromeDomeState* CD(Enemy* e) { return e->boss->cd; }
static bool cdIsVulnerable(const Enemy* e) { return e->boss->cd->vulnerableTimer > 0; }

// The fist's HorizontalFlipped (its attack boxes' too)
static void cdSetPunchFlipped(Enemy* e, bool flipped)
{
	e->boss->cd->punchFlipped = flipped;
	e->c.boxAnimFlipped = flipped;
}

static void cdInit(Enemy* e, const AttackList* attacks, const AnimSet* pov)
{
	ChromeDomeState* cd = calloc(1, sizeof(ChromeDomeState));
	e->boss->cd = cd;
	if (!cd)
		return;
	cd->missileLaunchAttack = attackAt(attacks, BD(e)->cdMissileLaunchAttack);
	cd->punchAttack = attackAt(attacks, BD(e)->cdPunchAttack);
	animatorInit(&cd->punch, e->c.anim.set); // (2d\Animations\Bosses\ChromeDome\ChromeDome)
	if (pov) {
		animatorInit(&cd->hud, pov);
		animatorInit(&cd->hudOverlay, pov);
		cd->hasHUD = true;
	}
	e->c.shieldWeakSpots = true; // (ShieldSetup: WeakSpots)
	e->c.boxAnimator = &cd->punch;
	e->c.boxAnimFirstPerson = true;
}

static void cdSetAnim(Animator* a, const char* name)
{
	int i = animFind(a->set, name);
	animatorSetAnim(a, i < 0 ? 0 : i); // (CurrentAnimationName)
}

// AnimatedGameObject.Visible (Character's: its weapon's with it, unless paused)
static void cdSetVisible(Character* c, bool v)
{
	c->anim.visible = v;
	if (c->hasEquip)
		c->equip.visible = !c->equip.paused && v;
}

// ChromeDome.Reset (after BossHenchman's): no missiles, wings shut, the fist and the view stopped; his summons'
// group's members wait inactive, his from the start
static void cdReset(Enemy* e, Scene* s)
{
	ChromeDomeState* cd = CD(e);
	struct BossState* b = B(e);
	cd->missileLaunchDelayTimer = 0;
	e->c.equipmentVulnerable = false;
	cd->vulnerableTimer = 0;
	cd->wasTimeOut = false;
	cd->summonedWavesForBarrel = 0;
	cd->toVisible = cd->toPunch = false;
	animatorReset(&cd->punch);
	animatorStop(&cd->punch);
	cdSetPunchFlipped(e, false);
	if (cd->hasHUD) {
		animatorReset(&cd->hud);
		animatorStop(&cd->hud);
		animatorReset(&cd->hudOverlay);
		animatorStop(&cd->hudOverlay);
	}
	cd->tossedCount = 0;
	int gi = BD(e)->cdSpawnGroup;
	if (!gBossGroups || gi < 0 || gi >= gBossGroups->groupCount)
		return;
	const LvlGroup* g = &gBossGroups->groups[gi];
	for (int k = 0; k < g->memberCount; k++) {
		SceneObject* o = sceneLevelObject(s, gBossGroups->members[g->firstMember + k]);
		if (o) {
			o->startActive = false;
			sceneSetActive(s, o, false);
			if (o->kind == OBJ_ENEMY)
				((Enemy*)o)->creator = e;
			if (b->activeSummonCount < BOSS_MAX_SUMMONS)
				b->activeSummons[b->activeSummonCount++] = o;
		}
	}
}

// ChromeDome.Tick (after the rest): his fist and his view
static void cdTick(Enemy* e, float dt)
{
	ChromeDomeState* cd = CD(e);
	animatorTick(&cd->punch, dt);
	if (cd->hasHUD) {
		animatorTick(&cd->hud, dt);
		animatorTick(&cd->hudOverlay, dt);
	}
}

// ChromeDome.IsReadyToAttack: not while roaming between missiles of a special
static bool cdIsReadyToAttack(const Enemy* e)
{
	const ChromeDomeState* cd = e->boss->cd;
	if (cd->missileLaunchCount > 0 && e->boss->currentPattern == PATTERN_SPECIAL_ATTACK)
		return e->c.state != HENCH_ROAMING;
	return true;
}

// ChromeDome.ChangePattern (true: handled): from roaming into the special, its counter goes on
static bool cdChangePattern(Enemy* e, int pattern)
{
	struct BossState* b = B(e);
	if (b->currentPattern == PATTERN_ROAM && pattern == PATTERN_SPECIAL_ATTACK) {
		b->currentPattern = pattern;
		b->specialCurrent = 0;
		return true;
	}
	return false;
}

// ChromeDome.StartAction (true: his own): the missiles (fired while he roams), the first-person attack
static bool cdStartAction(Enemy* e, Scene* s, uint8_t action)
{
	enemyReleaseCurrentSlot(e, s);
	switch (action) {
	case CD_ACTION_MISSILE_LAUNCH:
		CD(e)->missileLaunchDelayTimer = BD(e)->missileLaunchDelay;
		return true;
	case CD_ACTION_FIRST_PERSON_ATTACK:
		changeState(e, s, CD_FP_INTRO);
		return true;
	}
	return false;
}

// ChromeDome.StopAction's start: ending an action while roaming, his missiles start right away
static void cdMissilesRightAway(Enemy* e) { CD(e)->missileLaunchDelayTimer = 0.0001f; }

// ChromeDome.StartSpecial (after BossHenchman's): its missiles fly while he roams
static void cdAfterStartSpecial(Enemy* e)
{
	CD(e)->missileLaunchCount = 0;
	if (B(e)->currentPattern == PATTERN_SPECIAL_ATTACK)
		changePattern(e, PATTERN_ROAM);
}

// ChromeDome.CleanupSpawnedObjects (after Boss's): his barrel goes
static void cdCleanupSpawnedObjects(Enemy* e, Scene* s)
{
	ChromeDomeState* cd = CD(e);
	if (cd->barrel)
		sceneSetActive(s, cd->barrel, false); // (Despawn)
	cd->barrel = NULL;
}

// ProcessMessage 88: the fist's next punch (where it lands, which side), shown and held at its start
static void cdStartPunch(Enemy* e, float x, float y, bool flipped)
{
	ChromeDomeState* cd = CD(e);
	cd->punchDesiredOffset[0] = x;
	cd->punchDesiredOffset[1] = y;
	cdSetPunchFlipped(e, flipped);
	cd->punchOffset[0] = 275;
	cd->punchOffset[1] = 0;
	cd->punch.visible = true;
	animatorReplay(&cd->punch);
	cd->punch.paused = true;
	cd->toVisible = true;
	cd->punchOffsetTimer = 0;
}

// The first-person states' common start: out of reach and out of sight
static void cdFirstPersonStart(Enemy* e)
{
	Character* c = C(e);
	c->canBeHurt = false;
	charResetSpeed(c);
	c->collisionMask = 0;
	c->collisionType = 0;
	c->shadowVisible = false; // (HasShadow)
}

// (the view's helmet and UI back up, the fist stopped, if they weren't)
static void cdEnsureHelmet(ChromeDomeState* cd)
{
	if (cd->hasHUD && strcmp(animatorName(&cd->hud), "Helmet") != 0) {
		cdSetAnim(&cd->hud, "Helmet");
		cdSetAnim(&cd->hudOverlay, "Ui");
		cdSetAnim(&cd->punch, "Fppunch");
		animatorStop(&cd->punch);
	}
}

// GameObjectPoolManager.SpawnInstancedGroup of his summons' group: a pooled copy of each member, where it was placed
static void cdSummonEnemies(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	int gi = BD(e)->cdSpawnGroup;
	if (!gBossGroups || gi < 0 || gi >= gBossGroups->groupCount)
		return;
	const LvlGroup* g = &gBossGroups->groups[gi];
	for (int i = 0; i < g->memberCount; i++) {
		int idx = gBossGroups->members[g->firstMember + i];
		SceneObject* src = sceneLevelObject(s, idx);
		if (!src)
			continue;
		SceneObject* o = sceneSpawnPooled(s, poolFor(s, idx), src->initialPos);
		if (o && o->kind == OBJ_ENEMY)
			((Enemy*)o)->creator = e;
		if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
			b->activeSummons[b->activeSummonCount++] = o;
	}
}

// ChromeDome.StateRoaming's missiles (after BossHenchman's roaming): one at each delay, the first at a player; the
// last brings on the special (or the super special) and the attack's end
static void cdRoamingMissiles(Enemy* e, Scene* s, float dt)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (c->stateChanged || !(cd->missileLaunchDelayTimer > 0))
		return;
	cd->missileLaunchDelayTimer -= dt;
	if (!(cd->missileLaunchDelayTimer <= 0))
		return;
	c->currentAttack = cd->missileLaunchAttack;
	const AttackStats* cur = c->currentAttack;
	if (cur && cur->projectileAttack >= 0) {
		const AttackStats* pa = attackAt(s->attacks, cur->projectileAttack);
		Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 }; // (GetProjectileSpawnDirection)
		Projectile* m = projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
		if (m) {
			float cx, cy;
			attackPositionCenter(e, &cx, &cy);
			m->cdShouldTargetPlayer = cd->missileLaunchCount == 0;
			m->cdTargetArea = rectOffset(d->roamPacingArea, (int)cx, (int)cy); // (RoamPacingArea.OffsetExt)
			scenePlaySound(s, d->missileLaunchSound);
			fxSpawn(s, d->missileLaunchShootDustFXPath, m->c.obj.pos);
		}
	}
	cd->missileLaunchCount++;
	if (cd->missileLaunchCount < d->missileLaunchCount) {
		cd->missileLaunchDelayTimer = d->missileLaunchDelay;
		return;
	}
	cd->missileLaunchDelayTimer = 0;
	changePattern(e, PATTERN_SPECIAL_ATTACK);
	stopAction(e, s);
	enemyStopAttack(c, s, false);
	cd->missileLaunchCount = 0;
}

static void cdStateIntro(Enemy* e, Scene* s, int step, float dt)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		play(e, "Fpjumpin");
		c->tossScaleTimer = 0;
		c->tossScaleStepCount = 0;
		cd->summonedWavesForBarrel = 0;
		break;
	case STEP_TICK:
		if (c->anim.visible) {
			bool done = charUpdateTossed(c, s, dt);
			// (AnimationOffset: his pivot, scaled with him)
			const float* pv = BD(e)->cdTossedScalePivotOffset;
			c->animOffset = (Vec3){ pv[0] * (c->scale - 1), pv[1] * (c->scale - 1), 0 };
			if (done)
				changeState(e, s, CD_FP_INTRO_FADE_OUT);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void cdStateIntroFadeOut(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	static const uint8_t black[4] = { 0, 0, 0, 255 };
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		contextFadeOut(BD(e)->fadeOutDuration, black);
		break;
	case STEP_TICK:
		if (gContextFade.state == FADER_FADED_OUT)
			changeState(e, s, CD_FP_FADE_IN);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void cdStateFadeIn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		if (cd->hasHUD) {
			cdSetAnim(&cd->hud, "Helmet");
			cdSetAnim(&cd->hudOverlay, "Ui");
		}
		cdSetAnim(&cd->punch, "Fppunch");
		animatorStop(&cd->punch);
		contextFadeIn(BD(e)->fadeInDuration);
		cdSummonEnemies(e, s);
		cd->summonedWavesForBarrel++;
		break;
	case STEP_TICK:
		if (gContextFade.state == FADER_FADED_IN)
			changeState(e, s, CD_FP_ATTACK);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// Vector2.Clamp(Zero, One)
static float cdClamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// The fist's next punch, when it's free and he's ready: at a random player on screen (tried up to 63 times), its
// spot on the camera's side of that player
static void cdTryPunch(Enemy* e, Scene* s)
{
	ChromeDomeState* cd = CD(e);
	const LvlBoss* d = BD(e);
	float vx = 275, vy = 0; // (FirstPersonPunchBaseOffset)
	if (s->playerCount > 0) { // (GetGameObjectsOfType<Player>: the scene's players)
		int num = 64;
		while (--num > 0) {
			Player* pl = s->players[sceneRandomInt(s, "ChromeDome.StateFirstPersonAttack", 0, s->playerCount - 1)];
			if (pl && !charIsDead(&pl->c) && !pl->c.cvt->isInStateKO(&pl->c) && pl->c.obj.visibleOnScreen) {
				float ccx = s->camera->x + CAMERA_FRAME_W / 2.0f; // (CenterPos)
				cdSetPunchFlipped(e, pl->c.obj.pos.x < ccx);
				int num2 = (int)(CAMERA_FRAME_W / 2.0f) - 8;
				int num3 = (int)fmaxf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]);
				int height = (int)fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]) - num3;
				Rect r3 = cd->punchFlipped ? (Rect){ (int)ccx - num2, num3, num2, height } : (Rect){ (int)ccx, num3, num2, height };
				float fx = cdClamp01((pl->c.obj.pos.x - (float)r3.x) / (float)r3.w);
				float fy = cdClamp01((pl->c.obj.pos.y - (float)r3.y) / (float)r3.h);
				vx = 275.0f + fx * 175.0f;
				vy = 70.0f + fy * 130.0f;
				if (cd->punchFlipped)
					vx -= 115.0f;
				break;
			}
		}
	}
	cdStartPunch(e, vx, vy, cd->punchFlipped); // (message 88 to himself)
}

// Vector2.Lerp
static float cdLerp(float a, float b, float t) { return a + (b - a) * t; }

static void cdStateAttack(Enemy* e, Scene* s, int step, float dt)
{
	ChromeDomeState* cd = CD(e);
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		cdEnsureHelmet(cd);
		cd->wasTimeOut = false;
		c->localTimer = d->firstPersonAttackMaxDuration;
		break;
	case STEP_TICK: {
		// His view leans toward the players (the camera's target, from the pacing area's center)
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		Rect pa = rectOffset(d->roamPacingArea, (int)cx, (int)cy);
		float vx = (float)(pa.x + pa.w / 2), vy = (float)(pa.y + pa.h / 2); // (Rectangle.Center)
		float gx = s->camera->targetX - vx, gy = s->camera->targetY - vy;   // (GetGroupTargetPosition)
		float fx = cdClamp01((gx - -250.0f) / 500.0f), fy = cdClamp01((gy - -64.0f) / 128.0f);
		cd->hudOffset[0] = -30.0f + fx * 60.0f;
		cd->hudOffset[1] = -20.0f + fy * 40.0f;
		// A new wave when the last is gone (and, every few, the barrel)
		if (b->activeSummonCount <= 0) {
			cdSummonEnemies(e, s);
			cd->summonedWavesForBarrel++;
			if (cd->summonedWavesForBarrel >= d->summonedWavesForBarrelToSpawn && !cd->barrel) {
				const float* bp = d->barrelSpawnPosition;
				cd->barrel = sceneSpawnPooled(s, d->cdBarrelPool, (Vec3){ bp[0], bp[1], bp[2] });
				if (cd->barrel && cd->barrel->kind == OBJ_BREAKABLE) {
					heldItemThrow(cd->barrel, s, (Vec3){ 0, 0, gSettings.gravityAcceleration },
					              (Vec3){ 0, 0, d->barrelInitialFallSpeed }, (Vec3){ 0, 0, gSettings.gravityMaxSpeed });
					((Breakable*)cd->barrel)->destroyOnLanding = false;
				}
				cd->summonedWavesForBarrel = 0;
			}
		}
		// A summon tossed at him that's gone (hit his visor) hurts him
		for (int i = 0; i < b->activeSummonCount; i++) {
			SceneObject* o = b->activeSummons[i];
			if (o->kind != OBJ_ENEMY)
				continue;
			Enemy* se = (Enemy*)o;
			if (se->c.state != ENEMY_TOSSED)
				continue;
			bool known = false;
			for (int k = 0; k < cd->tossedCount; k++)
				if (cd->tossed[k] == se)
					known = true;
			if (!known && cd->tossedCount < CD_MAX_TOSSED)
				cd->tossed[cd->tossedCount++] = se;
		}
		for (int k = 0; k < cd->tossedCount; k++)
			if (!cd->tossed[k]->c.obj.active) {
				changeState(e, s, CD_FP_HURT);
				return;
			}
		if (cd->barrel && !cd->barrel->active) { // (his barrel too)
			cd->barrel = NULL;
			changeState(e, s, CD_FP_HURT);
			break;
		}
		if (d->firstPersonAttackMaxDuration > 0) {
			c->localTimer -= dt;
			if (!cd->punch.visible && c->localTimer <= 0) {
				changeState(e, s, CD_FP_FADE_OUT_TIME_OUT);
				break;
			}
		}
		if (!cd->punch.visible && bossTryStartAttack(e))
			cdTryPunch(e, s);
		if (!cd->punch.visible)
			break;
		if (cd->toVisible) { // (up into view)
			float tx = 280, ty = 90;
			if (cd->punchFlipped)
				tx = 325;
			cd->punchOffsetTimer += dt;
			float t = 1;
			if (d->punchToVisibleDuration > 0)
				t = cdClamp01(cd->punchOffsetTimer / d->punchToVisibleDuration);
			float sx = 275, sy = 0 + 175.0f + cd->hudOffset[1];
			if (cd->punchFlipped)
				sx += 65;
			cd->punchOffset[0] = cdLerp(sx, tx, t);
			cd->punchOffset[1] = cdLerp(sy, ty + cd->hudOffset[1], t);
			if (t >= 1) {
				cd->punchIntermediateOffset[0] = cd->punchOffset[0];
				cd->punchIntermediateOffset[1] = cd->punchOffset[1];
				cd->punchOffsetTimer = 0;
				cd->toVisible = false;
				cd->toPunch = true;
				cd->punch.paused = false;
				c->currentAttack = cd->punchAttack; // (StartAttack)
				startAttack(e, s);
			}
		} else if (cd->toPunch) { // (on to the spot)
			cd->punchOffsetTimer += dt;
			float t = 1;
			if (d->punchToPunchDuration > 0)
				t = cdClamp01(cd->punchOffsetTimer / d->punchToPunchDuration);
			cd->punchOffset[0] = cdLerp(cd->punchIntermediateOffset[0], cd->punchDesiredOffset[0], t);
			cd->punchOffset[1] = cdLerp(cd->punchIntermediateOffset[1], cd->punchDesiredOffset[1] + cd->hudOffset[1], t);
			if (t >= 1)
				cd->toPunch = false;
		} else if (cd->punch.finished) {
			enemyStopAttack(c, s, false);
			cd->punch.visible = false;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		enemyStopAttack(c, s, false);
		cd->tossedCount = 0;
		c->canBeHurt = true;
		break;
	}
}

static void cdStateHurtFP(Enemy* e, Scene* s, int step, float dt)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		cdEnsureHelmet(cd);
		scenePlaySound(s, d->firstPersonHurtSound);
		charStartTintedFlash(c, &gFlashHurt, FLASH_PLAY_ONCE);
		sceneCameraShake(s, d->firstPersonHurtShakeIntensity[0], d->firstPersonHurtShakeIntensity[1],
		                 d->firstPersonHurtShakeDuration);
		c->localTimer = 1;
		break;
	case STEP_TICK:
		c->localTimer -= dt;
		if (c->localTimer <= 0)
			changeState(e, s, CD_FP_FADE_OUT);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// StateFirstPersonAttackFadeOut / ...FadeOutTimeOut (timed out: no vulnerable wings after)
static void cdStateFadeOut(Enemy* e, Scene* s, int step, float dt, bool timeOut)
{
	(void)dt;
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	static const uint8_t black[4] = { 0, 0, 0, 255 };
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		cdEnsureHelmet(cd);
		contextFadeOut(BD(e)->fadeOutDuration, black);
		if (timeOut)
			cd->wasTimeOut = true;
		break;
	case STEP_TICK:
		if (gContextFade.state == FADER_FADED_OUT)
			changeState(e, s, CD_FP_OUTRO_FADE_IN);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

static void cdStateOutroFadeIn(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		cdFirstPersonStart(e);
		cdSetVisible(c, false);
		if (cd->hasHUD) {
			animatorStop(&cd->hud);
			animatorStop(&cd->hudOverlay);
		}
		animatorStop(&cd->punch);
		contextFadeIn(BD(e)->fadeInDuration);
		cleanupSpawnedObjects(e, s, true);
		break;
	case STEP_TICK:
		if (gContextFade.state == FADER_FADED_IN)
			changeState(e, s, CD_FP_OUTRO);
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		break;
	}
}

// ChromeDome.ReverseTossed: from his tossed size back down, a step at a time once his animation ends
static bool cdReverseTossed(Enemy* e, float dt)
{
	Character* c = C(e);
	const TanmAnim* an = &c->anim.set->anims[c->anim.anim];
	if (c->anim.frame == (int)an->frameCount - 1 && c->tossScaleTimer == 0) {
		c->tossScaleTimer = gSettings.tossScaleStepDuration;
		c->tossScaleStepCount = 0;
	}
	if (c->tossScaleTimer > 0) {
		c->tossScaleTimer -= dt;
		if (c->tossScaleTimer <= 0) {
			c->tossScaleStepCount++;
			if (c->tossScaleStepCount <= (float)gSettings.tossScaleStepCount) {
				// Easing.EaseIn (quadratic) from the largest scale to the smallest
				float t = c->tossScaleStepCount / (float)gSettings.tossScaleStepCount;
				c->scale = gSettings.tossScaleValues.max + (gSettings.tossScaleValues.min - gSettings.tossScaleValues.max) * t * t;
				const float* pv = BD(e)->cdTossedScalePivotOffset;
				c->animOffset = (Vec3){ pv[0] * (c->scale - 1), pv[1] * (c->scale - 1), 0 };
				c->tossScaleTimer = gSettings.tossScaleStepDuration;
			}
		}
	}
	return c->tossScaleStepCount > (float)gSettings.tossScaleStepCount;
}

static void cdStateOutro(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		cdFirstPersonStart(e);
		float cx, cy; // (TeleportTo: the attack area's center, on the floor)
		attackPositionCenter(e, &cx, &cy);
		uint16_t flags = 0;
		c->obj.pos = (Vec3){ cx, cy, (float)physicsHeightAt(s->map, cx, cy, &flags) };
		sceneInvalidate(s, &c->obj);
		cdSetVisible(c, true);
		play(e, "Fpfall");
		c->tossScaleTimer = 0;
		c->tossScaleStepCount = 0;
		break;
	}
	case STEP_TICK:
		if (cdReverseTossed(e, dt))
			changeState(e, s, CD_FP_RECOVERY);
		break;
	case STEP_DESTRUCTOR:
		c->collisionMask = COL_PLAYFIELD;
		c->collisionType = COL_ENEMY;
		c->scale = 1;
		c->animOffset = (Vec3){ 0, 0, 0 };
		c->renderLayer = NULL; // (OverrideRenderPriority.Clear)
		c->canBeHurt = true;
		break;
	}
}

static void cdStateRecovery(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeHurt = false;
		c->equipmentVulnerable = !cd->wasTimeOut;
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		play(e, "Fall");
		c->shadowVisible = true;
		break;
	case STEP_TICK:
		if (cd->wasTimeOut) {
			stopAction(e, s);
			changeState(e, s, ENEMY_GET_UP); // (message 89 to himself)
		} else {
			cd->vulnerableTimer = BD(e)->vulnerableDuration;
			changeState(e, s, CD_FP_VULNERABLE);
		}
		break;
	case STEP_DESTRUCTOR:
		c->canBeHurt = true;
		c->equipmentVulnerable = false;
		stopAction(e, s);
		break;
	}
}

static void cdStateVulnerable(Enemy* e, Scene* s, int step, float dt)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		if (!charAnimIs(c, "Fall"))
			play(e, "Fall");
		c->equipmentVulnerable = true;
		break;
	case STEP_TICK:
		cd->vulnerableTimer -= dt;
		if (cd->vulnerableTimer <= 0) {
			stopAction(e, s);
			changeState(e, s, ENEMY_GET_UP); // (message 89 to himself)
		}
		break;
	case STEP_DESTRUCTOR:
		c->equipmentVulnerable = false;
		break;
	}
}

// ChromeDome.StateGetUp: just his get-up animation, then idle
static void cdStateGetUp(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		play(e, F(e)->getUpAnim);
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

// ChromeDome.StateHurt: his own start (his wings open to hits; fallen while vulnerable), his vulnerable time
// running out first, then Enemy's
static void cdStateHurt(Enemy* e, Scene* s, int step, float dt)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, c->cls->gravityAcceleration };
		c->maxSpeed = (Vec3){ 0, 0, c->cls->gravityMaxSpeed };
		c->equipmentVulnerable = true;
		play(e, cdIsVulnerable(e) ? "Hitstunfall" : F(e)->hitstunAnim);
		charStartNormalHit(c, s, false);
		c->localTimer = c->hurtDuration;
		return;
	case STEP_TICK:
		if (cdIsVulnerable(e)) {
			cd->vulnerableTimer -= dt;
			if (cd->vulnerableTimer <= 0 && !charIsFrozen(c)) {
				stopAction(e, s);
				changeState(e, s, ENEMY_GET_UP); // (message 89 to himself)
				return;
			}
		}
		break;
	case STEP_DESTRUCTOR:
		c->equipmentVulnerable = false;
		break;
	}
	stateHurt(e, s, step, dt);
}

// Chrome Dome's states and his overrides of BossHenchman's (true: handled)
static bool cdRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK && B(e)->currentPattern == PATTERN_SPECIAL_ATTACK) {
			changeState(e, s, HENCH_ROAMING);
			return true;
		}
		bossStateIdle(e, s, step, dt);
		return true;
	case HENCH_ROAMING:
		henchStateRoaming(e, s, step, dt);
		if (step == STEP_TICK)
			cdRoamingMissiles(e, s, dt);
		return true;
	case ENEMY_GET_UP:            cdStateGetUp(e, s, step, dt); return true;
	case ENEMY_HURT:              cdStateHurt(e, s, step, dt); return true;
	case CD_FP_INTRO:             cdStateIntro(e, s, step, dt); return true;
	case CD_FP_INTRO_FADE_OUT:    cdStateIntroFadeOut(e, s, step, dt); return true;
	case CD_FP_FADE_IN:           cdStateFadeIn(e, s, step, dt); return true;
	case CD_FP_ATTACK:            cdStateAttack(e, s, step, dt); return true;
	case CD_FP_HURT:              cdStateHurtFP(e, s, step, dt); return true;
	case CD_FP_FADE_OUT:          cdStateFadeOut(e, s, step, dt, false); return true;
	case CD_FP_FADE_OUT_TIME_OUT: cdStateFadeOut(e, s, step, dt, true); return true;
	case CD_FP_OUTRO_FADE_IN:     cdStateOutroFadeIn(e, s, step, dt); return true;
	case CD_FP_OUTRO:             cdStateOutro(e, s, step, dt); return true;
	case CD_FP_RECOVERY:          cdStateRecovery(e, s, step, dt); return true;
	case CD_FP_VULNERABLE:        cdStateVulnerable(e, s, step, dt); return true;
	}
	return false;
}

// ChromeDome.GetAttackBoxDefaultType: his fist hits everyone (his summons and his barrel too)
static bool cdPunchShown(const Enemy* e) { return e->boss && e->boss->cd && e->boss->cd->punch.visible; }

// ChromeDome.Get3DAttackBoxDepth for his fist's boxes (after his own and his wings'): by box, below the fist
static bool cdAttackBoxDepth(const Character* c, int i, Range* out)
{
	const Enemy* e = (const Enemy*)c;
	if (!cdPunchShown(e))
		return false;
	int base = charAttackBoxCount(c) - (int)c->boxAnimator->set->frames[animatorFrame(c->boxAnimator)].attackCount;
	if (i < base)
		return false;
	static const float ranges[4][3] = { { -19, 19, 68 }, { -19, 13, 106 }, { -13, 20, 133 }, { -20, 40, 173 } };
	int k = i - base;
	if (k > 3)
		return false;
	float off = ranges[k][2] + e->boss->cd->punchPos[1] + 41.0f;
	*out = (Range){ ranges[k][0] + off, ranges[k][1] + off };
	return true;
}

// ChromeDome.Render's part the game reads back: his fist placed on the camera, while his view shows
static void cdRender(Enemy* e, Scene* s)
{
	ChromeDomeState* cd = CD(e);
	Character* c = C(e);
	if (!cd->hasHUD || !cd->hud.visible)
		return;
	cd->punchPos[0] = s->camera->x + -64.0f + cd->punchOffset[0];
	cd->punchPos[1] = s->camera->y + -48.0f + cd->punchOffset[1];
	c->boxAnimPos[0] = cd->punchPos[0];
	c->boxAnimPos[1] = cd->punchPos[1];
}

// The frame's Render for the scene's Chrome Domes (skipped while the context is faded out)
void enemyChromeDomeRender(Scene* s)
{
	if (gContextFade.state == FADER_FADED_OUT)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && o->active && isChromeDome((Enemy*)o))
			cdRender((Enemy*)o, s);
	}
}

// EquipmentRenderInFront: his wings are behind him, but while he comes down from his first-person attack and lies
// after it, or is hurt while vulnerable
static bool cdEquipmentBehind(const Enemy* e)
{
	uint8_t st = e->c.state;
	if (st == CD_FP_OUTRO || st == CD_FP_RECOVERY || st == CD_FP_VULNERABLE)
		return false;
	return !(st == ENEMY_HURT && cdIsVulnerable(e));
}

// ChromeDome.Render's first-person view, for drawing: his fist, his helmet's view and its UI, on the camera
bool enemyChromeDomeView(const Enemy* e, const Scene* s, ChromeDomeView* out)
{
	if (!isChromeDome(e) || !e->c.obj.active)
		return false;
	const ChromeDomeState* cd = e->boss->cd;
	if (!cd->hasHUD || !cd->hud.visible)
		return false;
	float vx = s->camera->x + -64.0f, vy = s->camera->y + -48.0f;
	*out = (ChromeDomeView){ .punch = &cd->punch, .hud = &cd->hud, .hudOverlay = &cd->hudOverlay,
	                         .x = vx + cd->punchOffset[0], .y = vy + cd->punchOffset[1],
	                         .hudX = vx + cd->hudOffset[0], .hudY = vy + cd->hudOffset[1], .flipped = cd->punchFlipped };
	return true;
}
