// Survival's boss transformations: PlayerMutation (Shredder's), BebopMutation, RocksteadyMutation, and Player's mutation
// parts (LoadMutation, ActivateMutation, the morph, the mutation states 83-86). Included at the end of player.c.
//
// A mutated player keeps its own state machine and animator; the mutation's animator is drawn instead (and its boxes,
// attack animations and projectile anchors are used) in the states the mutation knows (IsMutationRecognizedState), and
// the mutation's OnState* hooks follow the player's states. HP and MaxHP are the mutation's while it's active (the
// player's own kept aside, PlayerHealthStat.MutationActive).

const AnimSet* (*gMutationSetLoader)(const char* path);

static PlayerMutation* MU(Player* p) { return &p->mutation; }
static const LvlMutation* MI(const Player* p) { return p->mutation.info; }
static bool mutIs(const Player* p, const char* name) { return !strcmp(p->mutation.info->internalName, name); }
static const AttackList* mutAttacks(const Player* p) { return S((Player*)p)->attacks; }

bool playerIsMutationApplied(const Player* p) { return p->mutationLoaded && p->mutation.applied; }
static bool mutApplied(const Player* p) { return playerIsMutationApplied(p); }

// IsMutationMorphDelayActive
bool playerIsMutationMorphDelayActive(const Player* p) { return p->c.state == 86 || p->mutationPostMorphDelay > 0; }

// IsMutationAttackState: MutationAttack, Sprint, HeavySwingCharging, HeavySwingAttack
static bool mutAttackState(const Player* p)
{
	uint8_t s = p->c.state;
	return s == 83 || s == 2 || s == 24 || s == 25;
}

// IsMutationRecognizedState: those, idle, walk, jump, fall, land, hurt, knocked down, getting up, hitting a wall, posing,
// celebrating, reviving
static bool mutRecognizedState(const Player* p)
{
	switch (p->c.state) {
	case 0: case 1: case 2: case 3: case 4: case 5: case 37: case 38: case 52: case 84: case 85: case 73: case 69: case 70:
		return true;
	}
	return mutAttackState(p);
}

// (the animator the mutation's boxes and attacks come from in its states: GetAttackAnimator)
static bool mutShowsAnimator(const Player* p) { return mutApplied(p) && mutRecognizedState(p); }

// CurrentWalkSpeed / CurrentRunSpeed / CurrentSprintMinimumDuration / CurrentSprintMaximumDuration and the accelerations
static float mutWalkSpeed(const Player* p) { return MI(p)->walkSpeed; }
static float mutRunSpeed(const Player* p) { return MI(p)->runSpeed; }

// ---- PlayerMutation ----

static void mutSubRun(Player* p, uint8_t st, int step, float dt);

// (_subStateFSM.ChangeState / SetState)
static void mutSubChange(Player* p, uint8_t st)
{
	PlayerMutation* m = MU(p);
	m->subNext = st;
	mutSubRun(p, m->subState, STEP_DESTRUCTOR, 0);
	m->subPrevious = m->subState;
	m->subState = st;
	m->subChanged = true;
	mutSubRun(p, st, STEP_CONSTRUCTOR, 0);
}

static void mutSubSet(Player* p, uint8_t st)
{
	PlayerMutation* m = MU(p);
	m->subPrevious = 255;
	m->subState = st;
	mutSubRun(p, st, STEP_CONSTRUCTOR, 0);
}

static void mutAnimEvent(void* ctx, const Animator* a, const char* event);

// PlayerMutation.Reset (BebopMutation's: its gun's glow off too)
static void mutReset(Player* p)
{
	PlayerMutation* m = MU(p);
	animatorReset(&m->anim);
	m->animFlipped = p->c.obj.flipped;
	m->anim.visible = false;
	flashStop(&m->flash);
	mutSubSet(p, 0);
	m->applied = false;
	m->hitWallComplete = false;
	m->poseActive = false;
	m->poseAnim[0] = 0;
	m->outlineGlowTimer = 0;
	m->trailCount = m->trailFirst = 0; // (_outlineMotionTrail.Reset, then Following its animator)
	m->trailTimer = 0;
	m->specialRechargeTimer = (float)(gSettings.maxNP / 2);
	if (m->hasBlastFX) {
		animatorReset(&m->blastFX);
		animatorStop(&m->blastFX);
	}
}

// _outlineMotionTrail.Tick (MotionTrail(3, 0.02, 2), GameSettings.MutationOutlineTrailEnabled, true in every level):
// every 0.02 s two items, halfway and all the way from the last one to where its animator is (both its position as is
// when either one's hidden). Drawing only.
#define MUT_TRAIL_CAP 6
static void mutTrailAdd(PlayerMutation* m, const __typeof__(m->trail[0])* it)
{
	int slot;
	if (m->trailCount < MUT_TRAIL_CAP)
		slot = (m->trailFirst + m->trailCount++) % MUT_TRAIL_CAP;
	else {
		slot = m->trailFirst;
		m->trailFirst = (m->trailFirst + 1) % MUT_TRAIL_CAP;
	}
	m->trail[slot] = *it;
}

static void mutTrailTick(Player* p, float dt)
{
	PlayerMutation* m = MU(p);
	if (m->trailTimer > 0) {
		m->trailTimer -= dt;
		return;
	}
	m->trailTimer = 0.02f;
	const Character* c = &p->c;
	__typeof__(m->trail[0]) cur = {
		.visible = m->anim.visible,
		.x = c->obj.pos.x + c->animOffset.x,
		.y = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z),
		.frame = m->anim.set ? animatorFrame(&m->anim) : 0,
		.flipped = m->animFlipped,
	};
	__typeof__(m->trail[0]) prev = m->trailCount > 0 ? m->trail[(m->trailFirst + m->trailCount - 1) % MUT_TRAIL_CAP] : cur;
	for (int i = 0; i < 2; i++) {
		__typeof__(m->trail[0]) it = cur;
		if (prev.visible && cur.visible) {
			float t = (float)(i + 1) / 2.0f;
			it.x = prev.x + (cur.x - prev.x) * t;
			it.y = prev.y + (cur.y - prev.y) * t;
		}
		mutTrailAdd(m, &it);
	}
}

// Player.LoadMutation: PlayerMutation.Create, Setup and Init (its animator, its attacks)
static void playerLoadMutation(Player* p, int index)
{
	if (p->mutationLoaded && p->mutation.index == index)
		return;
	if (!gSurvival || index < 0 || index >= gSurvival->data->mutationCount)
		return;
	PlayerMutation* m = MU(p);
	memset(m, 0, sizeof(*m));
	m->info = &gSurvival->data->mutations[index];
	m->index = index;
	const AnimSet* set = gMutationSetLoader ? gMutationSetLoader(m->info->animSet) : NULL;
	if (!set)
		return;
	animatorInit(&m->anim, set);
	m->anim.onEvent = mutAnimEvent;
	m->anim.eventCtx = p;
	m->anim.audible = NULL; // (IsVisibleOnScreen: the player's; never told its audibility: always audible)
	const AttackList* atk = mutAttacks(p);
	const LvlMutation* in = m->info;
	m->standard = attackAt(atk, in->standardAttack);
	m->standardMoving = attackAt(atk, in->standardMovingAttack);
	m->standardAir = attackAt(atk, in->standardAirAttack);
	m->standardFinisher = attackAt(atk, in->standardAttackFinisher);
	m->standardMovingFinisher = attackAt(atk, in->standardMovingAttackFinisher);
	m->sprint = attackAt(atk, in->sprintAttack);
	m->heavySwing = attackAt(atk, in->heavySwingAttack);
	m->heavySwingCharged = attackAt(atk, in->heavySwingAttackCharged);
	m->special = attackAt(atk, in->specialAttack);
	m->dive = attackAt(atk, in->diveAttack);
	if (mutIs(p, "Bebop") && gMutationSetLoader) { // (BebopMutation.Init: its gun's glow)
		const AnimSet* fx = gMutationSetLoader(gSurvival->data->bebopMutationBlastFXSet);
		if (fx) {
			animatorInit(&m->blastFX, fx);
			m->hasBlastFX = true;
		}
	}
	p->mutationLoaded = true;
	p->loadedMutationIndex = index;
}

static void playerUnloadMutation(Player* p)
{
	p->mutationLoaded = false;
	p->loadedMutationIndex = 255;
}

// PlayerMutation.Activate
static void mutActivate(Player* p)
{
	PlayerMutation* m = MU(p);
	mutReset(p);
	m->anim.visible = true;
	animatorSetAnim(&m->anim, animFind(m->anim.set, "Idle"));
	m->applied = true;
	m->counterShouldActivate = false;
	m->counterActivated = false;
	m->counterChargeTimeoutTimer = 0;
}

// (PlayerHealthStat.MutationActive: HP and MaxHP read the mutation's)
static void mutSetHealthActive(Player* p, bool active)
{
	if (active == p->mutationHPActive)
		return;
	if (active) {
		p->normalHP = p->c.hp;
		p->normalMaxHP = p->c.maxHP;
		p->c.maxHP = p->mutationMaxHP;
		p->c.hp = p->mutationHP;
	} else {
		p->mutationHP = p->c.hp;
		p->mutationMaxHP = p->c.maxHP;
		p->c.maxHP = p->normalMaxHP;
		p->c.hp = p->normalHP;
	}
	p->mutationHPActive = active;
}

// Player.OnActivateMutationComplete
static void onActivateMutationComplete(Player* p, bool keepOldMutationHP)
{
	playerAddStatusEffect(p, PLAYER_STATUS_MUTATION, false, 0);
	bool had = p->activeMutationIndex != 255;
	p->activeMutationIndex = p->mutation.index;
	if (p->mutationHPActive)
		mutSetHealthActive(p, false);
	p->mutationMaxHP = MI(p)->maxHP;
	if (gSurvival && gSurvival->info->kidsMode)
		p->mutationMaxHP += 2;
	if (!keepOldMutationHP || !had)
		p->mutationHP = p->mutationMaxHP;
	mutSetHealthActive(p, true);
	p->mutationQuickMorphCooldown = 0.1f;
	mutActivate(p);
	p->hudSpawnIDShowTimer = 0;
	// (message 44: the HUD's portrait)
	if (p->chr->kind == TCHR_KIND_KARAI) { // Karai.OnActivateMutationComplete: her lightning mode over
		p->lightningModeActive = false;
		p->lightningModeComboPointsHigh = 0;
		karaiOverlayStop(p);
		computeMovementSpeedMultiplier(p);
		charSetAnimationSpeed(&p->c, 1);
	}
}

// Player.ActivateMutation
void playerActivateMutation(Player* p, bool keepOldMutationHP, bool animateMorph)
{
	if (!p->mutationLoaded)
		return;
	Ctx c = ctxOf(p);
	if (animateMorph) {
		changeState(&c, 86);
		return;
	}
	onActivateMutationComplete(p, keepOldMutationHP);
	changeState(&c, PLAYER_STATE_IDLE);
}

// SurvivalInfo.OnSpawnedIn's: LoadMutation(Create(info)), ActivateMutation(false, animateMorph: true)
void playerApplyMutation(Player* p, int mutation)
{
	playerLoadMutation(p, mutation);
	playerActivateMutation(p, false, true);
}

// StartMutationQuickMorphVFX
static void startMutationQuickMorphVFX(Player* p)
{
	if (p->mutationQuickMorphCooldown > 0)
		return;
	SceneObject* o = gSurvival ? sceneSpawnPooled(S(p), gSurvival->data->mutationMorphFXPool,
	                                              (Vec3){ p->c.obj.pos.x, p->c.obj.pos.y - 0.03f, p->c.obj.pos.z }) : NULL;
	if (o && o->kind == OBJ_FX)
		fxSetAnimation((FX*)o, "End");
	charStartTintedFlash(&p->c, &gFlashMutationMorphStop, FLASH_PLAY_ONCE);
	p->mutationQuickMorphCooldown = 0.1f;
}

// Player.OnDeactivateMutationComplete
static void onDeactivateMutationComplete(Player* p)
{
	removeStatusEffect(p, PLAYER_STATUS_MUTATION);
	p->activeMutationIndex = 255;
	mutSetHealthActive(p, false);
	mutReset(p); // (Deactivate)
	// (message 45)
	playerUnloadMutation(p);
	charStartTintedFlash(&p->c, &p->reviveFlash, FLASH_PLAY_ONCE);
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_IDLE);
}

// DeactivateMutation (message 146)
static void deactivateMutation(Player* p, bool animateMorph)
{
	if (!p->mutationLoaded)
		return;
	if (animateMorph)
		startMutationQuickMorphVFX(p);
	onDeactivateMutationComplete(p);
	Ctx c = ctxOf(p);
	changeState(&c, PLAYER_STATE_GET_UP);
}

// NotifyDeactivateMutation (message 146 to itself: DeactivateMutation, then in survival the perks still running are
// back on it, SurvivalInfo.ReapplyPerksTo)
static void notifyDeactivateMutation(Player* p, bool animateMorph)
{
	deactivateMutation(p, animateMorph);
	if (gSurvival)
		survivalMessage(gSurvival, 46, (intptr_t)p);
}

// StartMutationAttack / StartMutationPose
static void startMutationAttack(Player* p, const AttackStats* attack)
{
	if (!mutApplied(p))
		return;
	p->mutationNextAttack = attack;
	Ctx c = ctxOf(p);
	changeState(&c, 83);
}

static void startMutationPose(Player* p, const char* anim)
{
	if (!mutApplied(p))
		return;
	snprintf(MU(p)->poseAnim, sizeof(MU(p)->poseAnim), "%s", anim ? anim : "");
	Ctx c = ctxOf(p);
	changeState(&c, 85);
}

// PlayerMutation.SetupCurrentAttack (StartAttack): the finisher's line now and then; Shredder's counter and dive kick
static void mutStartAttack(Player* p, const AttackStats* a)
{
	PlayerMutation* m = MU(p);
	m->currentAttack = a;
	if (!a)
		return;
#ifdef SURVIVAL_DEBUG
	extern int gSurvivalDebugFrame;
	if (getenv("SCNMUT"))
		printf("  [mut] f%d start attack %s\n", gSurvivalDebugFrame, a->name);
#endif
	// (Info.StandardAttackFinisherVOChance = 0.1f first)
	if ((a == m->standardFinisher || a == m->standardMovingFinisher) &&
	    sceneRandomDouble(S(p), "PlayerMutation.SetupCurrentAttack") < (double)0.1f)
		scenePlaySound(S(p), MI(p)->comboFinisherSound);
	if (a == m->special && MI(p)->specialIsCounter) {
		if (m->counterActivated) {
			m->counterActivated = false;
			mutSubChange(p, 2);
		} else {
			mutSubChange(p, 1);
		}
	} else if (a == m->dive) {
		mutSubChange(p, 3);
	}
}

static void mutStopAttack(Player* p)
{
	if (MU(p)->subState != 0)
		mutSubChange(p, 0); // (CleanupCurrentAttack)
	MU(p)->currentAttack = NULL;
}

// PlayerMutation.BeforeHurt: Shredder's counter charging catches the hit instead
static bool mutBeforeHurt(Player* p)
{
	if (MU(p)->subState == 1) {
		MU(p)->counterShouldActivate = true;
		p->c.canBeHurt = false;
		return false;
	}
	return true;
}

static bool mutCanRechargeSpecial(const Player* p) { return p->c.currentAttack != p->mutation.special; }

static void mutStartSpecialCounterAttack(Player* p)
{
	MU(p)->counterActivated = true;
	startMutationAttack(p, MU(p)->special);
}

// PlayerMutation.OnDiveBounce (message 103)
static void mutOnDiveBounce(Player* p)
{
	const LvlMutation* in = MI(p);
	if (in->diveBounceAnim[0])
		animatorSetAnim(&MU(p)->anim, animFind(MU(p)->anim.set, in->diveBounceAnim));
	p->c.speed = (Vec3){ p->c.speed.x, 0, in->diveKickBounceImpulse };
	p->c.maxSpeed = (Vec3){ p->c.speed.x, p->c.speed.y, charGravityMax(&p->c) };
	p->c.accel.z = in->diveKickBounceAccel;
}

// PlayerMutation.Tick (Player.Tick's, before Character's): its animator, its sub-states, its special's recharge
static void mutTick(Player* p, float dt)
{
	PlayerMutation* m = MU(p);
	float before = m->specialRechargeTimer;
	animatorTick(&m->anim, dt);
	mutSubRun(p, m->subState, STEP_TICK, dt);
	flashTick(&m->flash, dt);
	if (mutCanRechargeSpecial(p)) {
		if (playerHasStatusEffect(p, PLAYER_STATUS_INFINITE_NINJA_POWER)) {
			m->specialRechargeTimer = (float)gSettings.maxNP;
		} else {
			float v = m->specialRechargeTimer + dt * MI(p)->specialAttackRechargeSpeed;
			m->specialRechargeTimer = v < (float)gSettings.maxNP ? v : (float)gSettings.maxNP;
		}
	}
	m->outlineGlowTimer += dt;
	mutTrailTick(p, dt);
	if (m->hasBlastFX) // (BebopMutation.Tick)
		animatorTick(&m->blastFX, dt);
	if (before < m->specialRechargeTimer && m->specialRechargeTimer >= (float)gSettings.maxNP)
		startNinjaPowerGainFX(p);
}

// PlayerMutation.AnimationMessageReceived: the player's (SpawnFX, then Player.AnimationMessageReceived); BebopMutation's
// laser frenzy shots each way and its gun's charge glow
static void mutAnimEvent(void* ctx, const Animator* a, const char* event)
{
	Player* p = ctx;
	PlayerMutation* m = MU(p);
	// PlayerMutation.AnimationMessageReceived: AnimationMessageHandler.HandleMessage (its SpawnFX), then the owner's
	// AnimationMessageReceived, which handles it again (AnimatedGameObject's): a mutation's effects spawn twice
	fxSpawnFromMessage(p->c.scene, event, p->c.obj.pos, a, m->animFlipped, p->c.obj.flipped);
	charOnAnimationEvent(&p->c, a, event);
	if (!mutIs(p, "Bebop"))
		return;
	static const struct { const char* name; float dir; } kShots[] = {
		{ "ShootR", 0.0f }, { "ShootDR", (float)3.14159265358979323846 / 4.0f }, { "ShootD", (float)3.14159265358979323846 / 2.0f },
		{ "ShootDL", (float)3.14159265358979323846 * 3.0f / 4.0f }, { "ShootL", (float)3.14159265358979323846 },
		{ "ShootUL", 3.926991f }, { "ShootU", 4.712389f }, { "ShootUR", 5.4977875f },
	};
	for (unsigned i = 0; i < sizeof(kShots) / sizeof(kShots[0]); i++)
		if (!strcmp(event, kShots[i].name)) {
			m->laserDir = kShots[i].dir;
			fxSpawnFromMessage(p->c.scene, "Shoot", p->c.obj.pos, a, m->animFlipped, p->c.obj.flipped); // (base's again)
			charOnAnimationEvent(&p->c, a, "Shoot");
			return;
		}
	if (!strcmp(event, "ShowChargeFX") && m->hasBlastFX) {
		animatorSetAnim(&m->blastFX, animFind(m->blastFX.set, "Charging"));
		animatorReplay(&m->blastFX);
	}
}

// Character.GetProjectileSpawnPosition with the mutation's animator (GetAttackAnimator): its first anchor, else the top
// of its frame
static Vec3 mutProjectileSpawnPosition(Player* p)
{
	const Animator* an = &MU(p)->anim;
	const TanmFrame* f = &an->set->frames[animatorFrame(an)];
	const Character* c = &p->c;
	float ax = c->obj.pos.x + c->animOffset.x, ay = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z);
	float vx, vy;
	if (f->anchorCount > 0) {
		const TanmAnchor* k = &an->set->anchors[f->anchorFirst];
		vx = ax + (MU(p)->animFlipped ? -k->x : k->x); // (GetAnchorPoint: at the animator's own facing)
		vy = ay + k->y + c->obj.pos.z;
	} else {
		vx = c->obj.pos.x;
		vy = c->obj.pos.y - (float)f->rectH;
	}
	return (Vec3){ vx, c->obj.pos.y, c->obj.pos.z - (vy - c->obj.pos.y) };
}

// (ParisMath.Vector2FromAngle: tiny components zeroed)
static Vec3 vecFromAngle(float a)
{
	float x = (float)cos((double)a), y = (float)sin((double)a);
	if (fabsf(x) < 1e-7f)
		x = 0;
	if (fabsf(y) < 1e-7f)
		y = 0;
	return (Vec3){ x, y, 0 };
}

// Player.GetProjectileSpawnDirection while mutated (BebopMutation: its laser frenzy's shot direction)
static Vec3 mutProjectileSpawnDirection(Player* p, const AttackStats* attack)
{
	PlayerMutation* m = MU(p);
	if (mutIs(p, "Bebop") && m->special && attack == attackAt(mutAttacks(p), m->special->projectileAttack)) {
		Vec3 v = vecFromAngle(m->laserDir);
		if (p->c.obj.flipped)
			v.x = -v.x; // (InvertFacing)
		return v;
	}
	return (Vec3){ p->c.obj.flipped ? -1.0f : 1.0f, 0, 1 };
}

// PlayerMutation.ShootProjectileAttack (RocksteadyMutation's: its gun's spread, its grenade rain)
static bool mutShootProjectileAttack(Player* p, const AttackStats* attack)
{
	PlayerMutation* m = MU(p);
	Scene* s = S(p);
	const AttackList* atk = mutAttacks(p);
	if (mutIs(p, "Rocksteady")) {
		const AttackStats* gun = m->heavySwing ? attackAt(atk, m->heavySwing->projectileAttack) : NULL;
		const AttackStats* gun2 = m->heavySwingCharged ? attackAt(atk, m->heavySwingCharged->projectileAttack) : NULL;
		const AttackStats* rain = m->special ? attackAt(atk, m->special->projectileAttack) : NULL;
		if (attack && (attack == gun || attack == gun2)) {
			Vec3 pos = mutProjectileSpawnPosition(p);
			Vec3 dir = mutProjectileSpawnDirection(p, attack);
			float ang = (float)atan2((double)dir.y, (double)dir.x); // (Vector3.Angle: atan2 of x, y; 0..2pi)
			if (fabsf(ang - (float)3.14159265358979323846 * 2.0f) < 1.401298e-45f)
				ang = 0;
			if (ang < 0)
				ang = (float)3.14159265358979323846 * 2.0f + ang;
			spawnProjectile(p, attack, pos, dir, 0);
			int n = gSurvival->data->rocksteadyMutationBlastSpreadCount;
			float step = (float)3.14159265358979323846 / 180.0f * (float)gSurvival->data->rocksteadyMutationBlastSpreadAngle;
			for (int i = 0; i < n - 1; i++) {
				Vec3 d = vecFromAngle(ang + (float)((i / 2 + 1) * (i % 2 != 0 ? 1 : -1)) * step);
				d.z = dir.z;
				spawnProjectile(p, attack, pos, d, 0);
			}
			return true;
		}
		if (attack && attack == rain) {
			Vec3 pos = mutProjectileSpawnPosition(p);
			int n = gSurvival->data->rocksteadyMutationSpecialGrenadeCount;
			float a = sceneRandomFloat(s, "RocksteadyMutation.ShootProjectileAttack", 0, (float)3.14159265358979323846 * 2.0f);
			for (int j = 0; j < n; j++) {
				float r1 = sceneRandomFloat(s, "RocksteadyMutation.ShootProjectileAttack", 0.8f, 1.2f);
				float r2 = sceneRandomFloat(s, "RocksteadyMutation.ShootProjectileAttack", 0.8f, 1.2f);
				Vec3 d = vecFromAngle(a);
				d = (Vec3){ d.x * r1, d.y * r1, r2 };
				spawnProjectile(p, attack, pos, d, 0);
				a += sceneRandomFloat(s, "RocksteadyMutation.ShootProjectileAttack", (float)3.14159265358979323846 / 4.0f,
				                      (float)3.14159265358979323846 / 2.0f);
			}
			return true;
		}
	}
	spawnProjectile(p, attack, mutProjectileSpawnPosition(p), mutProjectileSpawnDirection(p, attack), 0);
	return true;
}

// ---- PlayerMutation's state hooks (after the player's state) ----

static void mutPlay(Player* p, const char* name) { animatorSetAnim(&MU(p)->anim, animFind(MU(p)->anim.set, name)); }
static bool mutAnimIs(Player* p, const char* name) { return !strcmp(animatorName(&MU(p)->anim), name); }

static void mutOnStateIdle(Player* p, int step)
{
	const LvlMutation* in = MI(p);
	Animator* a = &MU(p)->anim;
	if (step == STEP_CONSTRUCTOR) {
		if ((!in->landAnim[0] || !mutAnimIs(p, in->landAnim) || a->finished) && in->idleAnim[0] && !mutAnimIs(p, in->idleAnim))
			mutPlay(p, in->idleAnim);
	} else if (step == STEP_TICK) {
		if (in->landAnim[0] && mutAnimIs(p, in->landAnim) && a->finished)
			mutPlay(p, in->idleAnim);
	}
}

static void mutOnStateWalk(Player* p, int step)
{
	if (step != STEP_CONSTRUCTOR)
		return;
	if (p->c.vehicleType != VEHICLE_NONE) {
		if (!mutAnimIs(p, MI(p)->idleAnim))
			mutPlay(p, MI(p)->idleAnim);
	} else {
		mutPlay(p, MI(p)->walkAnim);
	}
}

static void baseStateAttack(Ctx* c, int step, float dt, bool enableInterruptWithBackflip);

static void mutOnStateSprint(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	PlayerMutation* m = MU(p);
	const LvlMutation* in = MI(p);
	switch (step) {
	case STEP_CONSTRUCTOR:
		mutPlay(p, in->sprintAnim);
		if (m->sprint)
			setAttackOverride(p, m->sprint); // (CurrentPlayerAttack = SprintAttack)
		if (in->sprintCanHover)
			p->c.animOffset = (Vec3){ in->sprintHoverOffset[0], in->sprintHoverOffset[1], in->sprintHoverOffset[2] };
		m->hoverTimer = 0;
		break;
	case STEP_TICK:
		if (in->sprintCanHover) {
			float k = (float)(sin((double)(m->hoverTimer * in->sprintHoverSpeed)) + 1.0) / 2.0f * in->sprintHoverIntensity;
			p->c.animOffset = (Vec3){ in->sprintHoverOffset[0], in->sprintHoverOffset[1], in->sprintHoverOffset[2] + k };
			m->hoverTimer += dt;
		}
		break;
	case STEP_DESTRUCTOR:
		p->c.animOffset = (Vec3){ 0, 0, 0 };
		break;
	}
	if (m->sprint)
		baseStateAttack(c, step, dt, true);
}

static void mutOnStateHitWall(Player* p, int step)
{
	PlayerMutation* m = MU(p);
	const LvlMutation* in = MI(p);
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		const CharClass* t = ch->cls;
		ch->speed = (Vec3){ t->groundHorizontalBounce.speed * (float)(-hValue(p)), 0, t->groundVerticalBounce.speed };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->accel = (Vec3){ t->groundHorizontalBounce.deceleration, 0, charGravityAccel(&p->c) };
		if (in->sprintAnim[0] && !mutAnimIs(p, in->hitWallAnim))
			mutPlay(p, in->hitWallAnim);
		if (m->sprint) {
			sceneCameraShake(S(p), 3, 3, 0.15f);
			// (BodyComponent.GetCollisionAtWorldPos)
			int left = (int)ch->obj.pos.x + ch->box.x;
			FX* fx = fxSpawn(S(p), gSettings.hitVFXPath, (Vec3){ (float)(!ch->obj.flipped ? left + ch->box.w : left), ch->obj.pos.y - 0.1f,
			                                                   ch->obj.pos.z + ch->cls->hitSparkWallOffsetZ });
			if (fx) {
				fxPlay(fx, "Hitsparkwall");
				fx->obj.flipped = ch->speed.x < 0;
			}
		}
		m->hitWallComplete = false;
		break;
	}
	case STEP_TICK:
		if (!onGround(p))
			break;
		if (in->hitWallRecoveryAnim[0]) {
			if (!mutAnimIs(p, in->hitWallRecoveryAnim))
				mutPlay(p, in->hitWallRecoveryAnim);
			if (m->anim.finished)
				m->hitWallComplete = true;
		} else {
			m->hitWallComplete = true;
		}
		break;
	}
}

static void mutOnStateJump(Player* p, int step)
{
	if (step == STEP_CONSTRUCTOR)
		mutPlay(p, MI(p)->jumpAnim);
}

static void mutOnStateFall(Player* p, int step)
{
	if (step == STEP_CONSTRUCTOR && MI(p)->fallAnim[0] && !mutAnimIs(p, MI(p)->fallAnim))
		mutPlay(p, MI(p)->fallAnim);
}

static void mutOnStateLand(Player* p, int step)
{
	if (step == STEP_CONSTRUCTOR && MI(p)->landAnim[0] && !mutAnimIs(p, MI(p)->landAnim))
		mutPlay(p, MI(p)->landAnim);
}

static void mutOnStateHurt(Player* p, int step)
{
	if (step != STEP_CONSTRUCTOR)
		return;
	if (MI(p)->hurtAnim[0] && !mutAnimIs(p, MI(p)->hurtAnim))
		mutPlay(p, MI(p)->hurtAnim);
	else
		mutPlay(p, MI(p)->idleAnim);
}

static void mutOnStateIdleAnim(Player* p, int step) // (OnStateRevive / OnStateReviveRecovery)
{
	if (step == STEP_CONSTRUCTOR && !mutAnimIs(p, MI(p)->idleAnim))
		mutPlay(p, MI(p)->idleAnim);
}

static void mutOnStateKnockdownFall(Player* p, int step)
{
	const LvlMutation* in = MI(p);
	if (step == STEP_CONSTRUCTOR) {
		if (in->knockdownAscendingAnim[0] && !mutAnimIs(p, in->knockdownAscendingAnim))
			mutPlay(p, in->knockdownAscendingAnim);
	} else if (step == STEP_TICK) {
		if (p->c.speed.z <= 0 && animIs(p, "KnockdownFall") && in->knockdownDescendingAnim[0] &&
		    !mutAnimIs(p, in->knockdownDescendingAnim))
			mutPlay(p, in->knockdownDescendingAnim);
	}
}

static void mutOnStateGetUp(Player* p, int step)
{
	const LvlMutation* in = MI(p);
	if (step == STEP_CONSTRUCTOR) {
		if (animIs(p, "KnockdownDown")) {
			if (in->downAnim[0] && !mutAnimIs(p, in->downAnim))
				mutPlay(p, in->downAnim);
		} else if (animIs(p, "KnockdownGetup") && in->getUpAnim[0] && !mutAnimIs(p, in->getUpAnim)) {
			mutPlay(p, in->getUpAnim);
		}
	} else if (step == STEP_TICK) {
		if (animIs(p, "KnockdownGetup") && in->getUpAnim[0] && !mutAnimIs(p, in->getUpAnim))
			mutPlay(p, in->getUpAnim);
	}
}

static void mutOnStateAttack(Player* p, int step)
{
	if (step == STEP_CONSTRUCTOR)
		mutStartAttack(p, p->c.currentAttack);
	else if (step == STEP_DESTRUCTOR)
		mutStopAttack(p);
}

static void mutOnStateHeavySwingCharging(Player* p, int step)
{
	PlayerMutation* m = MU(p);
	if (!mutIs(p, "Bebop") || !m->hasBlastFX) // (PlayerMutation's: nothing)
		return;
	switch (step) { // BebopMutation's: its gun's glow
	case STEP_CONSTRUCTOR:
		if (m->currentAttack == m->heavySwing)
			animatorStop(&m->blastFX);
		break;
	case STEP_TICK:
		if (m->blastFX.finished && strcmp(animatorName(&m->blastFX), "Active") != 0)
			animatorSetAnim(&m->blastFX, animFind(m->blastFX.set, "Active"));
		break;
	case STEP_DESTRUCTOR:
		animatorStop(&m->blastFX);
		break;
	}
}

static void mutOnStateHeavySwingAttack(Player* p, int step)
{
	const LvlMutation* in = MI(p);
	if (step == STEP_CONSTRUCTOR && in->heavySwingLungeEnabled) {
		p->c.accel = (Vec3){ in->heavySwingLungeDeceleration, 0, p->c.accel.z };
		p->c.speed = (Vec3){ (float)hValue(p) * in->heavySwingLungeSpeed, 0, p->c.speed.z };
		p->c.maxSpeed = (Vec3){ p->c.maxSpeed.x * 0.0f, p->c.maxSpeed.y * 0.0f, p->c.maxSpeed.z * 1.0f };
	}
}

static void mutOnStatePose(Player* p, int step)
{
	PlayerMutation* m = MU(p);
	if (step == STEP_CONSTRUCTOR) {
		m->poseActive = true;
		if (m->poseAnim[0])
			mutPlay(p, m->poseAnim);
	} else if (step == STEP_TICK) {
		if (m->anim.finished)
			m->poseActive = false;
	} else if (step == STEP_DESTRUCTOR) {
		m->poseActive = false;
		m->poseAnim[0] = 0;
	}
}

static void mutOnStateCelebration(Player* p, int step)
{
	const LvlMutation* in = MI(p);
	if (step == STEP_CONSTRUCTOR) {
		mutPlay(p, in->celebrationAnim[0] ? in->celebrationAnim : in->idleAnim);
	} else if (step == STEP_TICK) {
		if (MU(p)->anim.finished && in->celebrationReturnToIdle && !mutAnimIs(p, in->idleAnim))
			mutPlay(p, in->idleAnim);
	}
}

// ---- PlayerMutation's sub-states ----

static void baseStateHeavySwingCharging(Ctx* c, int step, float dt, bool isSpecial, const char* action, const AttackStats* release,
                                        const char* chargingAnim, float chargingDuration, const AttackStats* charged);

static void mutSubRun(Player* p, uint8_t st, int step, float dt)
{
	PlayerMutation* m = MU(p);
	const LvlMutation* in = MI(p);
	Character* ch = &p->c;
	switch (st) {
	case 1: { // SubStateSpecialCounterCharging
		Ctx c = ctxOf(p);
		baseStateHeavySwingCharging(&c, step, dt, true, "HeavySwing", m->special, in->specialCounterChargingAnim, 0, NULL);
		switch (step) {
		case STEP_CONSTRUCTOR:
			m->counterChargeTimeoutTimer = 0;
			p->heldAttackNoManualRelease = true;
			m->counterShouldActivate = false;
			break;
		case STEP_TICK:
			if (!ch->currentAttack)
				break;
			if (m->counterShouldActivate) {
				p->heldAttackShouldUnleash = true;
				p->attackButtonForceReleaseHold = true;
				break;
			}
			m->counterChargeTimeoutTimer += dt;
			if (in->specialCounterTimeoutTimeLimit > 0 && m->counterChargeTimeoutTimer >= in->specialCounterTimeoutTimeLimit) {
				p->attackButtonForceReleaseHold = true;
				startMutationPose(p, in->specialCounterChargeTimeoutAnim);
			}
			break;
		case STEP_DESTRUCTOR:
			ch->canBeHurt = true;
			break;
		}
		break;
	}
	case 2: // SubStateSpecialCounterAttack
		if (step == STEP_CONSTRUCTOR)
			ch->canBeHurt = false;
		else if (step == STEP_DESTRUCTOR)
			ch->canBeHurt = true;
		break;
	case 3: { // SubStateDiveKick
		Ctx c = ctxOf(p);
		const AttackStats* cur = ch->currentAttack;
		switch (step) {
		case STEP_CONSTRUCTOR: {
			float sx = (cur ? cur->displacement.speed : 0) * (float)hValue(p);
			if (in->diveKickNoDive) {
				ch->speed = (Vec3){ sx, 0, 0 };
				ch->maxSpeed = (Vec3){ ch->speed.x, ch->speed.y, charGravityMax(&p->c) };
				ch->accel.z = charGravityAccel(&p->c);
			} else {
				ch->speed = (Vec3){ sx, 0, p->settings->diveKickInitialVerticalSpeed };
				ch->maxSpeed = (Vec3){ ch->speed.x, ch->speed.y, charGravityMax(&p->c) };
				ch->accel.z = playerDiveKickGravity(p);
			}
			m->localTimer = 2;
			m->diveKickTimer = 0;
			break;
		}
		case STEP_TICK:
			m->localTimer -= dt;
			m->diveKickTimer += dt;
			if (ch->col.camera.x != 0 || ch->col.correction.x != 0)
				ch->maxSpeed.x = 0;
			if ((!isOnGround(p) || !(m->diveKickTimer >= in->diveKickMinDuration)) && !(m->localTimer <= 0)) {
				DamageInfo* d = &ch->currentAttackDamage;
				if (ch->speed.z < 0 && d->valid && d->hasHit && !in->diveKickNoBounce && p->attackButtonHeldTimer >= 0.15f &&
				    getDirection(&c).x != 0) {
					p->attackButtonForceReleaseHold = true;
					damageInfoRefresh(d, false);
					mutOnDiveBounce(p); // (message 103)
				}
			}
			break;
		case STEP_POSTTICK: {
			DamageInfo* d = &ch->currentAttackDamage;
			if ((!d->valid || !d->hasHit || in->diveKickNoBounce) && checkHeavyAttack(&c, dt, false, false)) {
				if (ch->vehicleType == VEHICLE_NONE)
					spawnEnvFX(p, "DustJumpLanding", -0.1f, ch->obj.flipped);
			} else if (((isOnGround(p) || ch->col.correction.z != 0) && m->diveKickTimer >= in->diveKickMinDuration) ||
			           m->localTimer <= 0) {
				ch->attackState = ATTACK_RECOVERY;
				ch->wasStateInterrupted = false;
				bool moving = getDirection(&c).x != 0 || getDirection(&c).y != 0;
				if (!doSprintCheck(&c, moving))
					checkIdleInputs(&c, dt, m->anim.finished);
			}
			break;
		}
		case STEP_DESTRUCTOR:
			ch->maxSpeed.z = charGravityMax(&p->c);
			ch->accel.z = charGravityAccel(&p->c);
			break;
		}
		break;
	}
	}
}

// ---- Player's mutation states ----

// StateMutationAttack (83)
static void stateMutationAttack(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	switch (step) {
	case STEP_CONSTRUCTOR:
		checkChangeDirection(c);
		if (!mutApplied(p))
			break;
		setAttackOverride(p, p->mutationNextAttack ? p->mutationNextAttack : MU(p)->standard);
		p->mutationNextAttack = NULL;
		if (p->c.currentAttack) {
			const AttackStats* a = p->c.currentAttack;
			if (a->animLoop[0]) {
				p->c.hasAttackLoopTimer = true;
				p->c.attackLoopTimer = animDurationOf(&MU(p)->anim, animFind(MU(p)->anim.set, a->animLoop));
			}
			if (a == MU(p)->special && MI(p)->specialAttackDurationOverride > 0) {
				p->c.hasAttackLoopTimer = true;
				p->c.attackLoopTimer = MI(p)->specialAttackDurationOverride;
			}
		}
		break;
	case STEP_TICK:
		if (p->heavySwingChargeFX && strcmp(animatorName(&p->heavySwingChargeFX->anim), "Attack") != 0 && p->c.currentAttack &&
		    animIs(p, p->c.currentAttack->animRecovery))
			fxSetAnimation(p->heavySwingChargeFX, "Attack");
		break;
	case STEP_DESTRUCTOR:
		if (p->heavySwingChargeFX)
			p->heavySwingChargeFX->obj.active = false;
		p->heavySwingChargeFX = NULL;
		break;
	}
	baseStateAttack(c, step, dt, true);
	if (step == STEP_CONSTRUCTOR && mutApplied(p) && p->c.currentAttack && p->c.currentAttack == MU(p)->special &&
	    MI(p)->specialIsCounter && MU(p)->counterActivated) {
		mutPlay(p, p->c.currentAttack->animLoop);
		p->c.hasAttackLoopTimer = true;
		p->c.attackLoopTimer = 0;
	}
	if (mutApplied(p))
		mutOnStateAttack(p, step);
}

// StateMutationHitWall (84)
static void stateMutationHitWall(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	if (step == STEP_TICK && (!mutApplied(p) || MU(p)->hitWallComplete)) {
		changeState(c, PLAYER_STATE_IDLE);
		return;
	}
	if (mutApplied(p))
		mutOnStateHitWall(p, step);
}

// StateMutationPose (85)
static void stateMutationPose(Ctx* c, int step, float dt)
{
	(void)dt;
	Player* p = c->p;
	if (step == STEP_TICK && (!mutApplied(p) || !MU(p)->poseActive)) {
		changeState(c, PLAYER_STATE_IDLE);
		return;
	}
	if (mutApplied(p))
		mutOnStatePose(p, step);
}

// StateMutationMorph (86): the morph's FX on it until its "MutationDone" message, then the mutation's on
static void stateMutationMorph(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Character* ch = &p->c;
	switch (step) {
	case STEP_CONSTRUCTOR: {
		ch->canBeHurt = false;
		SceneObject* o = gSurvival ? sceneSpawnPooled(S(p), gSurvival->data->mutationMorphFXPool,
		                                              (Vec3){ ch->obj.pos.x, ch->obj.pos.y + 0.03f, ch->obj.pos.z }) : NULL;
		FX* fx = o && o->kind == OBJ_FX ? (FX*)o : NULL;
		p->mutationMorphFX = fx;
		ch->localTimer = 0;
		if (fx) {
			fxSetAnimation(fx, "Mutation");
			fx->linkAttachmentOffset = (Vec3){ 0, 0.03f, 0 };
			fxSetLink(fx, &ch->obj);
			int i = animMessageIndex(&fx->anim, fx->anim.anim, "MutationDone", 0, false);
			ch->localTimer = i < 0 ? -1.0f : animDurationUntil(&fx->anim, fx->anim.anim, i);
			if (ch->localTimer <= 0)
				ch->localTimer = animCurrentDuration(&fx->anim);
		}
		charStartTintedFlash(ch, &gFlashMutationMorphStart, FLASH_PLAY_ONCE);
		ch->accel = (Vec3){ 0, 0, charGravityAccel(&p->c) };
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->speed = ch->maxSpeed;
		break;
	}
	case STEP_TICK:
		ch->localTimer -= dt;
		if (!(ch->localTimer <= 0) && p->mutationMorphFX && p->mutationMorphFX->obj.active)
			break;
		changeState(c, PLAYER_STATE_IDLE);
		break;
	case STEP_DESTRUCTOR:
		onActivateMutationComplete(p, false);
		charStartTintedFlash(ch, &gFlashMutationMorphStop, FLASH_PLAY_ONCE);
		p->mutationPostMorphDelay = 0.5f;
		p->mutationMorphFX = NULL;
		ch->canBeHurt = true;
		ch->isInvulnerable = true;
		p->invulnerabilityTimer = gSettings.playerGetUpInvulnerabilityDuration;
		break;
	}
}

// Player.Tick's mutation part (after the status effects): its tick, then the morph delays and its quick morph flashes
static void mutPlayerTick(Player* p, float dt)
{
	if (mutApplied(p))
		mutTick(p, dt);
	p->c.anim.audioOff = mutApplied(p); // (Animator.AudioMessageEnabled = !IsMutationApplied: the mutation's sounds instead)
}

static void mutPlayerTickEnd(Player* p, float dt)
{
	if (p->mutationPostMorphDelay > 0)
		p->mutationPostMorphDelay -= dt;
	if (p->mutationQuickMorphCooldown > 0)
		p->mutationQuickMorphCooldown -= dt;
	bool recognized = mutRecognizedState(p);
	if (mutApplied(p) && p->mutationWasRecognizedState != recognized)
		startMutationQuickMorphVFX(p);
	p->mutationWasRecognizedState = recognized;
}

// Player.SelectStartState's: a mutation loaded on its info comes back on (keeping its HP)
static void mutSelectStartState(Player* p)
{
	if (p->loadedMutationIndex == 255 || !gSurvival || p->loadedMutationIndex >= gSurvival->data->mutationCount)
		return;
	int i = p->loadedMutationIndex;
	p->mutationLoaded = false; // (a new PlayerMutation)
	playerLoadMutation(p, i);
	playerActivateMutation(p, true, false);
	p->mutationWasRecognizedState = true;
}

// Player.BaseStateHeavySwingCharging for a mutation (its heavy swing; the counter special as isSpecial): the attack's
// loop held into its charging animation (on the mutation's animator), released or let go by itself into the swing
static void baseStateHeavySwingCharging(Ctx* c, int step, float dt, bool isSpecial, const char* action, const AttackStats* release,
                                        const char* chargingAnim, float chargingDuration, const AttackStats* charged)
{
	Player* p = c->p;
	Character* ch = &p->c;
	Animator* an = &p->mutation.anim; // (GetAttackAnimator: the mutation's, in these states)
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float wa = p->mutation.info->walkAcceleration;
		ch->maxSpeed = (Vec3){ 0, 0, charGravityMax(&p->c) };
		ch->accel = (Vec3){ wa, wa, charGravityAccel(&p->c) };
		p->heldAttackNoManualRelease = false;
		p->heldAttackShouldUnleash = false;
		setAttackOverride(p, release);
		startAttack(p, p->currentAttack);
		ch->hasAttackLoopTimer = false;
		ch->localTimer = 0;
		const float* o = p->mutation.info->heavySwingChargeFXOffset;
		Vec3 pos = ch->obj.pos;
		FX* fx = p->heavySwingChargeFX = fxSpawn(S(p), gSettings.heavyAttackChargeFX, (Vec3){ pos.x, pos.y + 0.01f, pos.z });
		if (fx) {
			fxPlay(fx, "Charging");
			fx->obj.flipped = ch->obj.flipped;
			fx->linkAttachmentOffset = (Vec3){ o[0] * (float)hValue(p), o[1], o[2] };
			fxSetLink(fx, &ch->obj);
			fx->obj.pos = fxChildPosition(fx);
		}
		challengesPlayerAction(S(p), action);
		p->forceHeavyAttackFullyCharged = false;
		break;
	}
	case STEP_TICK: {
		startSprintCheck(c);
		Vec2 d = getDirection(c);
		updateSprintCheck(p, dt, d.x != 0 || d.y != 0);
		const AttackStats* a = ch->currentAttack;
		bool holding = (p->heldAttackNoManualRelease || held(c, isSpecial ? PLAYER_BUTTON_SPECIAL : PLAYER_BUTTON_ATTACK)) &&
		               !p->heldAttackShouldUnleash;
		if (a && !strcmp(animatorName(an), a->animLoop)) {
			if (ch->localTimer <= 0) {
				if (holding) {
					animatorSetAnim(an, animFind(an->set, chargingAnim));
					ch->hasAttackLoopTimer = false;
					if (p->forceHeavyAttackFullyCharged)
						ch->localTimer = chargingDuration;
				} else {
					ch->hasAttackLoopTimer = true;
					ch->attackLoopTimer = 0;
				}
			} else if (!holding) {
				animatorSetAnim(an, animFind(an->set, a->animLoop));
				ch->hasAttackLoopTimer = true;
				ch->attackLoopTimer = 0;
			} else {
				scenePlaySound(S(p), p->pf->chargeAttackSoundLoop);
			}
		} else if (!strcmp(animatorName(an), chargingAnim)) {
			if (holding) {
				ch->localTimer += dt;
				if (ch->localTimer >= chargingDuration && charged) {
					animatorSetAnim(an, animFind(an->set, a ? a->animLoop : ""));
					setAttackOverride(p, charged);
					ch->currentAttackDamage = damageInfoGenerate(charged, &ch->obj);
					if (p->radicalModeTimer > 0)
						ch->currentAttackDamage.damage *= gSettings.radicalModeDmgMultiplier;
					if (p->heavySwingChargeFX)
						fxPlay(p->heavySwingChargeFX, "Hold");
					const float* o = p->mutation.info->heavySwingChargeSparkFXOffset;
					Vec3 pos = ch->obj.pos;
					FX* spark = fxSpawn(S(p), gSettings.heavyAttackChargeSparkFX,
					                    (Vec3){ pos.x + o[0] * (float)hValue(p), pos.y + o[1] + 0.01f, pos.z + o[2] });
					if (spark) {
						char anim[64];
						snprintf(anim, sizeof(anim), "Chargedspark%s", p->pf->internalName);
						fxPlay(spark, anim);
						spark->obj.flipped = ch->obj.flipped;
						fxSetLink(spark, &ch->obj);
					}
				}
			} else {
				animatorSetAnim(an, animFind(an->set, a ? a->animLoop : ""));
				ch->hasAttackLoopTimer = true;
				ch->attackLoopTimer = 0;
			}
		}
		a = ch->currentAttack;
		if ((p->heldAttackShouldUnleash || (a && !strcmp(animatorName(an), a->animLoop) && ch->hasAttackLoopTimer &&
		                                     ch->attackLoopTimer <= 0)) && !charIsFrozen(ch)) {
			if (isSpecial)
				mutStartSpecialCounterAttack(p);
			else
				changeState(c, PLAYER_STATE_HEAVY_SWING);
		} else if (shouldBackflip(p)) {
			doBackflipOrRoundoff(c, getDirection(c));
		} else if (shouldJump(p)) {
			changeState(c, PLAYER_STATE_JUMP);
		} else {
			updateAttack(p, dt, HOMING_NORMAL);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if ((!isSpecial && ch->nextState != PLAYER_STATE_HEAVY_SWING) || (isSpecial && ch->nextState != 83)) {
			if (p->heavySwingChargeFX)
				p->heavySwingChargeFX->obj.active = false;
			p->heavySwingChargeFX = NULL;
			stopAttack(p, isNextStateAnAttackState(p));
		}
		if (isSpecial) {
			p->specialButtonForceReleaseHold = true;
			p->specialButtonHeldTimer = 0;
		} else {
			p->attackButtonForceReleaseHold = true;
			p->attackButtonHeldTimer = 0;
		}
		break;
	}
}

// StateHeavySwingAttack (25) while mutated: the swing out, the charge glow on with it, the mutation's lunge
static void mutStateHeavySwing(Ctx* c, int step, float dt)
{
	Player* p = c->p;
	Animator* an = &p->mutation.anim;
	const AttackStats* heavy = p->mutation.heavySwing;
	switch (step) {
	case STEP_TICK: {
		handleDeflect(c);
		startSprintCheck(c);
		bool moving = !isZero(getDirection(c));
		updateSprintCheck(p, dt, moving);
		if (heavy && !strcmp(animatorName(an), heavy->animRecovery) && (checkSpecialAttack(c, true) || checkRadicalMode(c, true)))
			return;
		if (updateAttack(p, dt, HOMING_NORMAL)) {
			if (!doSprintCheck(c, moving))
				selectMovementState(c, true);
			return;
		}
		FX* glow = p->heavySwingChargeFX;
		if (glow && strcasecmp(animatorName(&glow->anim), "Attack") != 0 && heavy && !strcmp(animatorName(an), heavy->animRecovery)) {
			fxSetAnimation(glow, "Attack");
			fxSetLink(glow, NULL);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		if (p->heavySwingChargeFX)
			p->heavySwingChargeFX->obj.active = false;
		p->heavySwingChargeFX = NULL;
		stopAttack(p, isNextStateAnAttackState(p));
		p->attackButtonHeldTimer = 0;
		p->heavyAttackTriggerTimer = 0;
		break;
	}
	mutOnStateHeavySwingAttack(p, step);
}

// PlayerMutation.Render's part the game reads back: past its Reset, only there does the mutation's animator take the
// player's facing (and its attack and vulnerability boxes, its anchors, are that animator's). Player.Render renders it
// when ShouldRenderMutation (not blinked out, in a recognized state); the frame's Render is skipped while faded out.
void playerMutationRender(Scene* s)
{
	if (gContextFade.state == FADER_FADED_OUT)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind != OBJ_PLAYER || !o->active || !o->initialized)
			continue;
		Player* p = (Player*)o;
		if (mutApplied(p) && !p->c.invisibleFromBlinking && mutRecognizedState(p))
			MU(p)->animFlipped = o->flipped;
	}
}

static bool cvtOwnBoxFlipped(const Character* c) { return ((const Player*)c)->mutation.animFlipped; }

// ---- PlayerMutation.Render, for drawing ----

// (XNA's Color * float: each channel times it, truncated, clamped; then WithAlpha(1))
static void mutColorScaled(const uint8_t c[4], float k, uint8_t out[4])
{
	for (int i = 0; i < 3; i++) {
		int v = (int)((float)c[i] * k);
		out[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
	out[3] = 255;
}

// (ParisMath.Lerp(Color, Color, step))
static void mutColorLerp(const uint8_t a[4], const uint8_t b[4], float t, uint8_t out[4])
{
	for (int i = 0; i < 4; i++) {
		float v = (float)a[i] + ((float)b[i] - (float)a[i]) * t;
		out[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
	}
}

// (ColorHelper.ToHSV / FromHSV / WithHue, in whole numbers as the game has them)
static void mutToHSV(const uint8_t c[4], int* h, int* s, int* v)
{
	int r = c[0], g = c[1], b = c[2];
	int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
	*h = 0;
	if (d > 0) {
		if (r == mx)
			*h = (360 + 60 * (g - b) / d) % 360;
		else if (g == mx)
			*h = (120 + 60 * (b - r) / d) % 360;
		else
			*h = (240 + 60 * (r - g) / d) % 360;
	}
	*s = mx > 0 ? d * 255 / mx : 0;
	*v = mx;
}

static void mutWithHue(const uint8_t c[4], int hue, uint8_t out[4])
{
	int h, s, v;
	mutToHSV(c, &h, &s, &v);
	h = (hue + 360) % 360;
	int sector = h / 60, f = (h << 8) / 60 - (sector << 8);
	int p = v * (255 - s) >> 8, q = v * (255 - (s * f >> 8)) >> 8, t = v * (255 - (s * (255 - f) >> 8)) >> 8;
	int rgb[6][3] = { { v, t, p }, { q, v, p }, { p, v, t }, { p, q, v }, { t, p, v }, { v, p, q } };
	for (int i = 0; i < 3; i++)
		out[i] = (uint8_t)(sector < 6 ? rgb[sector][i] : 0);
	out[3] = c[3];
}

bool playerMutationDraw(const Player* p, const uint8_t menuColor[4], PlayerMutationDraw* out)
{
	const PlayerMutation* m = &p->mutation;
	const Character* c = &p->c;
	// ShouldRenderMutation: applied, the player shown (not blinked out), in a state the mutation knows
	if (!mutApplied(p) || !c->visible || c->invisibleFromBlinking || !mutRecognizedState(p) || !m->anim.set)
		return false;
	memset(out, 0, sizeof(*out));
	out->anim = &m->anim;
	out->flash = &m->flash;
	// The outline: pulsing from the hero's menu color * 1.5 to * 0.65 (sin(timer * 3))
	float step = ((float)sin((double)(m->outlineGlowTimer * 3.0f)) + 1.0f) / 2.0f;
	uint8_t bright[4], dark[4];
	mutColorScaled(menuColor, 1.5f, bright);
	mutColorScaled(menuColor, 0.65f, dark);
	mutColorLerp(bright, dark, step, out->outline);
	// The outline trail (MotionTrail.Render: every second item from the one the interval's progress picks, 1 with two
	// per tick; each one's outline from FillColorEnd, the oldest, to FillColorStart, the newest): the menu color to its
	// * 0.7 turned 40 degrees in hue
	uint8_t start[4] = { menuColor[0], menuColor[1], menuColor[2], menuColor[3] }, end[4], scaled[4];
	int hue, s, v;
	mutToHSV(menuColor, &hue, &s, &v);
	mutColorScaled(menuColor, 0.7f, scaled);
	mutWithHue(scaled, hue + 40, end);
	int visible = 0;
	for (int i = 1; i < m->trailCount; i += 2)
		visible += m->trail[(m->trailFirst + i) % MUT_TRAIL_CAP].visible;
	int k = 0;
	for (int i = 1; i < m->trailCount && k < 3; i += 2) {
		const __typeof__(m->trail[0])* it = &m->trail[(m->trailFirst + i) % MUT_TRAIL_CAP];
		if (!it->visible)
			continue;
		out->ghosts[k].frame = it->frame;
		out->ghosts[k].x = it->x;
		out->ghosts[k].y = it->y;
		out->ghosts[k].flipped = it->flipped;
		mutColorLerp(start, end, 1.0f - (float)(k + 1) / (float)visible, out->ghosts[k].color);
		k++;
	}
	out->ghostCount = k;
	// BebopMutation.Render: its gun's glow at the frame's first anchor
	if (m->hasBlastFX && m->blastFX.visible && m->blastFX.set) {
		const TanmFrame* fr = &m->anim.set->frames[animatorFrame(&m->anim)];
		float ax = 0, ay = 0;
		if (fr->anchorCount > 0) {
			ax = (float)m->anim.set->anchors[fr->anchorFirst].x;
			ay = (float)m->anim.set->anchors[fr->anchorFirst].y;
		}
		out->blastFX = &m->blastFX;
		out->blastX = c->obj.pos.x + c->animOffset.x + (p->c.obj.flipped ? -ax : ax);
		out->blastY = (c->obj.pos.y + c->animOffset.y) - (c->obj.pos.z + c->animOffset.z) + ay;
	}
	return true;
}

// Player.StopTintedFlashEffect
void playerStopTintedFlash(Player* p)
{
	flashStop(&p->c.flash);
	if (mutApplied(p))
		flashStop(&p->mutation.flash);
}
