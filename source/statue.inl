// The Statue of Tyranny (a Boss, not a BossHenchman: the sixteenth stage's first boss). It stands at the arena's
// back and slides about to attack: ground pounds (its arms' shock waves), tiara lasers across the floor, palm shots;
// every few attacks it slides off screen and back for its ballistic scream, then shuts down asleep (its Foot
// summoned meanwhile) and starts over. Its arms (its own set's "<anim>Fararm"/"<anim>Arm" animations, a little
// behind and in front of it) and its effect animator carry their own attack and vulnerability boxes (box layers).
// Included at the end of enemy.c (after shredder.inl).

enum { ST_POUND_WAVE = 20, ST_MOVE_TO_ATTACK_POSITION, ST_TIARA_LASER, ST_RETURN_FROM_ATTACK_POSITION, ST_MARA_PALMS,
       ST_PRE_BALLISTIC_SCREAM, ST_BALLISTIC_SCREAM, ST_PRE_SLEEP_MODE, ST_SLEEP_MODE, ST_POST_SLEEP_MODE };
enum { ST_ACTION_POUND_WAVE, ST_ACTION_TIARA_LASER, ST_ACTION_MARA_PALMS, ST_ACTION_BALLISTIC_SCREAM, ST_ACTION_SLEEP_MODE,
       ST_ACTION_COUNT };
#define ST_MAX_ACTIONS 32
#define ST_GAME_RESOLUTION_X 480.0f // (EngineSettings.GameResolution.X)

typedef struct StatueState {
	const AttackStats* poundWaveAttack, *tiaraLaserAttack, *maraPalmsAttack, *ballisticScreamAttack;
	Animator           bgArm, fgArm, specialFX, krang, antenna; // (Krang's and the antenna's: drawing only)
	int*               layerAnims;    // per main animation: its back arm's, front arm's and Krang's (-1: none)
	CharBoxLayer       layers[3];     // the back arm's, the front arm's, the effect's boxes
	Vec3               bgArmPos, fgArmPos;
	float              fxPos[2], krangPos[2], antennaPos[2];
	int                actionSequence[ST_MAX_ACTIONS], actionCount, actionIndex, actionNext, actionCurrent;
	int                attacksUntilBallisticScream;
	bool               slideTransitionActive, kickbackActive;
	Vec3               moveToAttackSourcePosition, attackPosition;
	uint8_t            moveToAttackNextState;
	int                tiaraLaserCounter;
	bool               deathWasBallistic;
	char               deathBallisticAnim[32];
} StatueState;

static bool isStatue(const Enemy* e) { return e->boss && e->boss->statue; }

static void statueFree(Enemy* e)
{
	if (e->boss->statue)
		free(e->boss->statue->layerAnims);
	free(e->boss->statue);
	e->boss->statue = NULL;
}
static StatueState* STS(Enemy* e) { return e->boss->statue; }

// Easing.Sine
static float sineIn(double s) { return (float)sin(s * 1.5707963705062866 - 1.5707963705062866) + 1.0f; }
static float sineOut(double s) { return (float)sin(s * 1.5707963705062866); }
static float sineInOut(double s) { return (float)(sin(s * 3.1415927410125732 - 1.5707963705062866) + 1.0) / 2.0f; }
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// Vector3.Lerp (ParisMath's: in double)
static Vec3 lerp3(Vec3 a, Vec3 b, double t) { return (Vec3){ lerpd(a.x, b.x, t), lerpd(a.y, b.y, t), lerpd(a.z, b.z, t) }; }
// Vector3.NormalizedOrZero
static Vec3 normalized3(Vec3 v)
{
	if (v.x == 0 && v.y == 0 && v.z == 0)
		return v;
	float inv = 1.0f / (float)sqrt((double)(v.x * v.x + v.y * v.y + v.z * v.z));
	return (Vec3){ v.x * inv, v.y * inv, v.z * inv };
}
static Vec3 v3(const float* f) { return (Vec3){ f[0], f[1], f[2] }; }

static void stSetPosition(Enemy* e, Scene* s, Vec3 v)
{
	e->c.obj.pos = v;
	sceneInvalidate(s, &e->c.obj);
}

// The main animator's 2D position (its render position: 20 up and back)
static void stMainPos2D(const Enemy* e, float* x, float* y)
{
	const Character* c = &e->c;
	Vec3 p = { c->obj.pos.x + c->animOffset.x, c->obj.pos.y + c->animOffset.y - 20.0f, c->obj.pos.z + c->animOffset.z - 20.0f };
	*x = p.x;
	*y = p.y - p.z;
}

// AnimatedObject2d.TryGetAnchorPointByName on an animator (global: at x, y, facing flipped)
static bool stAnchor(const Animator* a, const char* name, bool global, float x, float y, bool flipped, float* outX, float* outY)
{
	*outX = *outY = 0;
	if (!a->set)
		return false;
	const TanmFrame* fr = &a->set->frames[animatorFrame(a)];
	for (uint32_t k = 0; k < fr->anchorCount; k++) {
		const TanmAnchor* an = &a->set->anchors[fr->anchorFirst + k];
		if (strcmp(animString(a->set, an->name), name) != 0)
			continue;
		*outX = (float)an->x;
		*outY = (float)an->y;
		if (global) {
			*outX = x + (flipped ? -*outX : *outX);
			*outY = y + *outY;
		}
		return true;
	}
	return false;
}

static bool stMainAnchor(const Enemy* e, const char* name, float* outX, float* outY)
{
	float x, y;
	stMainPos2D(e, &x, &y);
	return stAnchor(&e->c.anim, name, true, x, y, e->c.obj.flipped, outX, outY);
}

static bool stFXIs(const StatueState* st, const char* name)
{
	return st->specialFX.set && st->specialFX.anim == animFind(st->specialFX.set, name);
}
static void stFXSet(StatueState* st, const char* name)
{
	if (st->specialFX.set)
		animatorSetAnim(&st->specialFX, animFind(st->specialFX.set, name));
}

static void statueInit(Enemy* e, const AttackList* attacks, const AnimSet* fxSet)
{
	StatueState* st = calloc(1, sizeof(StatueState));
	e->boss->statue = st;
	if (!st)
		return;
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	st->poundWaveAttack = attackAt(attacks, d->stPoundWaveAttack);
	st->tiaraLaserAttack = attackAt(attacks, d->stTiaraLaserAttack);
	st->maraPalmsAttack = attackAt(attacks, d->stMaraPalmsAttack);
	st->ballisticScreamAttack = attackAt(attacks, d->stBallisticScreamAttack);
	const AnimSet* set = c->anim.set;
	animatorInit(&st->bgArm, set);
	animatorInit(&st->fgArm, set);
	if (fxSet)
		animatorInit(&st->specialFX, fxSet);
	int n = set ? (int)set->hdr->animCount : 0;
	st->layerAnims = malloc((size_t)(n > 0 ? n : 1) * 3 * sizeof(int));
	for (int i = 0; st->layerAnims && i < n; i++) { // (_animationLayerInfos)
		char buf[96];
		const char* name = animString(set, set->anims[i].name);
		snprintf(buf, sizeof(buf), "%sFararm", name);
		st->layerAnims[i * 3] = animFind(set, buf);
		snprintf(buf, sizeof(buf), "%sArm", name);
		st->layerAnims[i * 3 + 1] = animFind(set, buf);
		st->layerAnims[i * 3 + 2] = -1; // (Krang's: its own set's, when the game loads it)
	}
	st->layers[0] = (CharBoxLayer){ .anim = &st->bgArm, .vulnDepth = d->stArmsVulnerabilityBoxDepth };
	st->layers[1] = (CharBoxLayer){ .anim = &st->fgArm, .vulnDepth = d->stArmsVulnerabilityBoxDepth };
	st->layers[2] = (CharBoxLayer){ .anim = &st->specialFX, .vulnDepth = c->cls->vulnerabilityBoxDepth };
	c->boxLayers = st->layers;
	c->boxLayerCount = 3;
	c->facingLocked = true; // (HorizontalFlipped: always !FaceRightOnStart)
}

// The game's Krang and antenna sets (drawing only), once loaded
void enemyStatueSetLayers(Enemy* e, const AnimSet* krang, const AnimSet* antenna)
{
	if (!isStatue(e))
		return;
	StatueState* st = STS(e);
	const AnimSet* set = e->c.anim.set;
	if (krang) {
		animatorInit(&st->krang, krang);
		st->krang.visible = false;
		for (int i = 0; st->layerAnims && set && i < (int)set->hdr->animCount; i++)
			st->layerAnims[i * 3 + 2] = animFind(krang, animString(set, set->anims[i].name));
	}
	if (antenna) {
		animatorInit(&st->antenna, antenna);
		animatorSetAnim(&st->antenna, animFind(antenna, BD(e)->stAntennaActiveAnim));
	}
}

// StatueOfTyranny.ApplyAnimationProperties: its layers follow it
static void stApplyAnimationProperties(Enemy* e)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	Vec3 p = c->obj.pos;
	bool f = c->obj.flipped;
	st->bgArmPos = (Vec3){ p.x + -32.0f * 0.0f, p.y + -32.0f * 1.0f, p.z + -32.0f * 1.0f };
	st->bgArm.playSpeed = c->anim.playSpeed;
	float kx, ky;
	if (stMainAnchor(e, "Krang", &kx, &ky)) {
		st->krangPos[0] = kx;
		st->krangPos[1] = ky;
	}
	st->krang.playSpeed = c->anim.playSpeed;
	if (stMainAnchor(e, "Antenna", &kx, &ky)) {
		st->antennaPos[0] = kx;
		st->antennaPos[1] = ky;
	}
	st->antenna.playSpeed = c->anim.playSpeed;
	// GetSpecialFXRenderPosition: its tiara laser at the tiara (its own "TiaraPoint" there)
	float rx, ry;
	if (st->specialFX.visible &&
	    (stFXIs(st, BD(e)->stFXTiaraLaserAnticAnim) || stFXIs(st, BD(e)->stFXTiaraLaserAnim)) &&
	    stMainAnchor(e, "TiaraLaserPoint", &rx, &ry)) {
		float tx, ty;
		stAnchor(&st->specialFX, "TiaraPoint", false, 0, 0, false, &tx, &ty);
		st->fxPos[0] = rx - (f ? -tx : tx);
		st->fxPos[1] = ry - ty;
	} else {
		st->fxPos[0] = p.x;
		st->fxPos[1] = p.y - p.z;
	}
	st->specialFX.playSpeed = c->anim.playSpeed;
	st->fgArmPos = (Vec3){ p.x + 32.0f * 0.0f, p.y + 32.0f * 1.0f, p.z + 32.0f * 1.0f };
	st->fgArm.playSpeed = c->anim.playSpeed;
	// (its box layers, where they are)
	st->layers[0] = (CharBoxLayer){ &st->bgArm, st->bgArmPos.x, st->bgArmPos.y - st->bgArmPos.z, f, st->bgArmPos.y, st->layers[0].vulnDepth };
	st->layers[1] = (CharBoxLayer){ &st->fgArm, st->fgArmPos.x, st->fgArmPos.y - st->fgArmPos.z, f, st->fgArmPos.y, st->layers[1].vulnDepth };
	st->layers[2] = (CharBoxLayer){ &st->specialFX, st->fxPos[0], st->fxPos[1], f, p.y, st->layers[2].vulnDepth };
}

// StatueOfTyranny.PlayLayeredAnimation
static void stPlayLayered(Enemy* e, Animator* a, int anim, bool keepFrame, float speed)
{
	if (!a->set)
		return;
	if (anim >= 0) {
		int frame = a->frame;
		float delay = a->delay;
		animatorSetAnim(a, anim);
		if (keepFrame) {
			a->frame = frame;
			a->delay = delay;
		} else {
			animatorReplay(a);
			a->delay = e->c.anim.delay;
		}
		a->playSpeed = speed;
		a->visible = true;
	} else {
		a->visible = false;
	}
}

// StatueOfTyranny.PlayAnimation (after Character's): its arms' and Krang's (by the exact name: the dictionary's key)
static void statueOnPlayAnimation(Enemy* e, const char* name, bool keepFrame, float speed)
{
	StatueState* st = STS(e);
	const AnimSet* set = e->c.anim.set;
	int i = -1;
	for (int k = 0; set && k < (int)set->hdr->animCount; k++)
		if (!strcmp(animString(set, set->anims[k].name), name)) {
			i = k;
			break;
		}
	stPlayLayered(e, &st->bgArm, i >= 0 && st->layerAnims ? st->layerAnims[i * 3] : -1, keepFrame, speed);
	stPlayLayered(e, &st->fgArm, i >= 0 && st->layerAnims ? st->layerAnims[i * 3 + 1] : -1, keepFrame, speed);
	stPlayLayered(e, &st->krang, i >= 0 && st->layerAnims ? st->layerAnims[i * 3 + 2] : -1, keepFrame, speed);
}

// ParisMath.GetRandomExclude
static int stRandomExclude(Scene* s, const char* site, int start, int end, int exclude)
{
	if (start > end) {
		int t = start;
		start = end;
		end = t;
	}
	if (exclude < start || exclude > end)
		return sceneRandomInt(s, site, start, end - 1); // (Next(start, end))
	if (exclude == start && exclude == end)
		return exclude;
	int num = exclude - start, num2 = end - exclude;
	int num3 = sceneRandomInt(s, site, 0, num + num2 - 1); // (Next(0, num + num2))
	return num3 < num ? start + num3 : start + 1 + num3;
}

// StatueOfTyranny.RepopulateActionSequence: its attacks by weight, shuffled, no attack twice in a row
static void stRepopulateActionSequence(Enemy* e, Scene* s)
{
	StatueState* st = STS(e);
	const LvlBoss* d = BD(e);
	st->actionIndex = 0;
	st->actionCount = 0;
	for (int i = 0; i < d->stPoundWaveRandomWeight && st->actionCount < ST_MAX_ACTIONS; i++)
		st->actionSequence[st->actionCount++] = ST_ACTION_POUND_WAVE;
	for (int i = 0; i < d->stTiaraLaserRandomWeight && st->actionCount < ST_MAX_ACTIONS; i++)
		st->actionSequence[st->actionCount++] = ST_ACTION_TIARA_LASER;
	for (int i = 0; i < d->stMaraPalmsRandomWeight && st->actionCount < ST_MAX_ACTIONS; i++)
		st->actionSequence[st->actionCount++] = ST_ACTION_MARA_PALMS;
	shuffleInts(s, "Helpers.Shuffle", st->actionSequence, st->actionCount);
	int prev = ST_ACTION_COUNT, num = 1;
	for (int l = 0; l < st->actionCount; l++) {
		int a = st->actionSequence[l];
		if (prev == a) {
			num++;
			if (num >= 2) {
				int k, b;
				do {
					k = stRandomExclude(s, "StatueOfTyranny.RepopulateActionSequence", 0, st->actionCount - 1, l);
					b = st->actionSequence[k];
				} while (b == a);
				st->actionSequence[l] = b;
				st->actionSequence[k] = a;
			}
		} else {
			num = 1;
		}
		prev = a;
	}
}

// StatueOfTyranny.Reset (after Boss's)
static void statueReset(Enemy* e, Scene* s)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	c->collisionMask &= (uint16_t)~(COL_PLAYFIELD | COL_CAMERA);
	charResetSpeed(c);
	c->displacementEnabled = false;
	Animator* layers[5] = { &st->bgArm, &st->fgArm, &st->krang, &st->antenna, &st->specialFX };
	for (int i = 0; i < 5; i++)
		if (layers[i]->set) { // (Krang's and the antenna's: only once the game loads them)
			animatorReset(layers[i]);
			// (the arms are BasicShadowAnimatedGameObjects: their Reset, UseRandomFrame on from the constructor, starts
			// them on a random frame of their animation; the idle played after puts them back on its first)
			if (i < 2) {
				int frames = layers[i]->set->anims[layers[i]->anim].frameCount;
				animatorSetFrame(layers[i], sceneRandomInt(s, "BasicAnimatedGameObject.Reset", 0, frames - 1));
			}
		}
	st->bgArm.visible = st->fgArm.visible = st->krang.visible = st->antenna.visible = st->specialFX.visible = false;
	stRepopulateActionSequence(e, s);
	st->actionCurrent = st->actionNext = ST_ACTION_COUNT;
	st->attacksUntilBallisticScream = sceneRandomInt(s, "StatueOfTyranny.Reset", (int)d->stBallisticScreamAttackRequirement.min,
	                                                 (int)d->stBallisticScreamAttackRequirement.max);
	play(e, getIdleAnim(c));
	stApplyAnimationProperties(e);
	if (st->antenna.set)
		animatorSetAnim(&st->antenna, animFind(st->antenna.set, d->stAntennaActiveAnim));
	applyInitialAttackCooldown(e, s);
	st->deathWasBallistic = false;
}

// StatueOfTyranny.SpawnArmProjectile: an arm's shot (its palm), or its pound's impact
static void stSpawnArmProjectile(Enemy* e, Scene* s, bool bg)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	const AttackStats* cur = c->currentAttack;
	const AttackStats* pa = cur && cur->projectileAttack >= 0 ? attackAt(s->attacks, cur->projectileAttack) : NULL;
	if (!pa)
		return;
	Animator* arm = bg ? &st->bgArm : &st->fgArm;
	Vec3 ap = bg ? st->bgArmPos : st->fgArmPos;
	float x, y;
	if (arm->set && arm->set->frames[animatorFrame(arm)].anchorCount > 0) { // (GetAnchorPoint(0), global)
		const TanmAnchor* an = &arm->set->anchors[arm->set->frames[animatorFrame(arm)].anchorFirst];
		x = ap.x + (c->obj.flipped ? -(float)an->x : (float)an->x);
	} else {
		stMainPos2D(e, &x, &y);
		x = c->obj.pos.x;
	}
	Vec3 v = { x, ap.y + 0.01f, 0 };
	if (bg && cur == st->maraPalmsAttack)
		v.y += d->stMaraPalmsBackArmSpawnOffsetY;
	if (cur == st->poundWaveAttack)
		v.z += (float)d->stPoundWaveProjectileHeightOffset;
	else if (cur == st->maraPalmsAttack)
		v.z += (float)d->stMaraPalmsProjectileHeightOffset;
	if (cur == st->poundWaveAttack) {
		FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ v.x, v.y - 0.01f, v.z });
		if (fx) {
			fx->obj.flipped = c->obj.flipped;
			fxPlay(fx, "SpecialdivekickGroundimpact");
		}
		if (!bg)
			sceneCameraShake(s, 3, 2, 0.15f);
	}
	if (cur == st->maraPalmsAttack) {
		projectileSpawn(s, &c->obj, pa, v, (Vec3){ -1, 0, 0 });
		SceneObject* m = sceneSpawnPooled(s, d->stMuzzleFlashPool, (Vec3){ v.x, v.y - 0.01f, v.z });
		if (m)
			m->flipped = c->obj.flipped;
	}
}

static void stArmEvent(void* ctx, const Animator* a, const char* event)
{
	Enemy* e = ctx;
	if (!strcmp(event, "Shoot"))
		stSpawnArmProjectile(e, e->c.scene, a == &STS(e)->bgArm);
}

static void stFXEvent(void* ctx, const Animator* a, const char* event)
{
	(void)a;
	Enemy* e = ctx;
	if (!strcmp(event, "Kickback"))
		STS(e)->kickbackActive = true;
}

static void statueHookEvents(Enemy* e)
{
	StatueState* st = STS(e);
	st->bgArm.onEvent = st->fgArm.onEvent = stArmEvent;
	st->bgArm.eventCtx = st->fgArm.eventCtx = e;
	st->specialFX.onEvent = stFXEvent;
	st->specialFX.eventCtx = e;
}

// StatueOfTyranny.GetProjectileSpawnPosition: at its "Shoot" anchor (its pound wave's a little up)
static Vec3 statueProjectileSpawnPosition(Enemy* e)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	float x, y;
	if (!stMainAnchor(e, "Shoot", &x, &y))
		x = c->obj.pos.x;
	Vec3 r = { x, c->obj.pos.y, 0 };
	if (c->currentAttack == st->poundWaveAttack)
		r.z += (float)BD(e)->stPoundWaveProjectileHeightOffset;
	return r;
}

// StatueOfTyranny.AnimationMessageReceived (after the rest): its effect starts
static void statueOnAnimationEvent(Enemy* e, const char* event)
{
	StatueState* st = STS(e);
	if (!strcmp(event, "TiaraLaser")) {
		stFXSet(st, BD(e)->stFXTiaraLaserAnticAnim);
		animatorReplay(&st->specialFX);
	} else if (!strcmp(event, "BallisticScream")) {
		stFXSet(st, BD(e)->stFXBallisticScreamStartAnim);
		animatorReplay(&st->specialFX);
	}
}

// StatueOfTyranny.Tick (after Boss's): its layers, its tiara laser's shot, its antenna; no displacement
static void statueTick(Enemy* e, Scene* s, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	if (st->bgArm.visible)
		animatorTick(&st->bgArm, dt);
	if (st->fgArm.visible)
		animatorTick(&st->fgArm, dt);
	if (st->krang.set && st->krang.visible)
		animatorTick(&st->krang, dt);
	if (st->antenna.set && st->antenna.visible)
		animatorTick(&st->antenna, dt);
	if (st->specialFX.set && st->specialFX.visible)
		animatorTick(&st->specialFX, dt);
	if (st->specialFX.finished && stFXIs(st, d->stFXTiaraLaserAnticAnim)) {
		stFXSet(st, d->stFXTiaraLaserAnim);
		Vec3 p = { c->obj.pos.x + 1.0f * (st->fxPos[0] - c->obj.pos.x), c->obj.pos.y + 0.0f * (st->fxPos[0] - c->obj.pos.x),
		           c->obj.pos.z + 0.0f * (st->fxPos[0] - c->obj.pos.x) };
		const AttackStats* cur = c->currentAttack;
		if (cur && cur->projectileAttack >= 0)
			projectileSpawn(s, &c->obj, attackAt(s->attacks, cur->projectileAttack), p, (Vec3){ -1, 0, 0 });
	}
	c->displacementEnabled = false;
	if (st->antenna.set && st->antenna.finished) {
		if (st->antenna.anim == animFind(st->antenna.set, d->stAntennaStartOverAnim))
			animatorSetAnim(&st->antenna, animFind(st->antenna.set, d->stAntennaActiveAnim));
		else if (st->antenna.anim == animFind(st->antenna.set, d->stAntennaShutDownAnim))
			animatorSetAnim(&st->antenna, animFind(st->antenna.set, d->stAntennaSleepAnim));
	}
	stApplyAnimationProperties(e);
}

static void statuePostTick(Enemy* e) { stApplyAnimationProperties(e); }

// StatueOfTyranny.GetAttackBoxType: everyone while it pounds, lasers or screams
static bool statueHitsEveryone(const Enemy* e)
{
	uint8_t st = e->c.state;
	return st == ST_TIARA_LASER || st == ST_BALLISTIC_SCREAM || st == ST_POUND_WAVE;
}

// StatueOfTyranny.ShouldIgnoreAttack: its own (and its own projectiles')
static bool statueIgnoresDamage(const Enemy* e, const DamageInfo* d)
{
	const SceneObject* o = d->owner;
	return o == &e->c.obj || (o && o->kind == OBJ_PROJECTILE && ((const Projectile*)o)->owner == &e->c.obj);
}

static int stPoundWaveRepeatCount(const Enemy* e) { return isEnraged(e) ? BD(e)->stPoundWaveRepeatCountEnraged : BD(e)->stPoundWaveRepeatCountNormal; }
static int stMaraPalmsRepeatCount(const Enemy* e) { return isEnraged(e) ? BD(e)->stMaraPalmsRepeatCountEnraged : BD(e)->stMaraPalmsRepeatCountNormal; }
static float stSleepModeDuration(const Enemy* e) { return isEnraged(e) ? BD(e)->stSleepModeDurationEnraged : BD(e)->stSleepModeDurationNormal; }

static void stSelectNextAction(Enemy* e, Scene* s)
{
	StatueState* st = STS(e);
	const LvlBoss* d = BD(e);
	if (st->actionNext != ST_ACTION_COUNT)
		return;
	if (st->attacksUntilBallisticScream <= 0) {
		st->actionNext = ST_ACTION_BALLISTIC_SCREAM;
		st->attacksUntilBallisticScream = sceneRandomInt(s, "StatueOfTyranny.SelectNextAction", (int)d->stBallisticScreamAttackRequirement.min,
		                                                 (int)d->stBallisticScreamAttackRequirement.max);
		return;
	}
	st->attacksUntilBallisticScream--;
	st->actionNext = st->actionSequence[st->actionIndex];
	st->actionIndex++;
	if (st->actionIndex >= st->actionCount)
		stRepopulateActionSequence(e, s);
}

// StatueOfTyranny.TryStartAttack
static bool statueTryStartAttack(Enemy* e, Scene* s)
{
	if (!isReadyToAttack(e))
		return false;
	stSelectNextAction(e, s);
	if (STS(e)->actionNext != ST_ACTION_COUNT)
		return e->target != NULL;
	return false;
}

static void stSelectPoundWavePosition(Enemy* e)
{
	const float* o = BD(e)->stAttackOriginPosition;
	STS(e)->attackPosition = (Vec3){ o[0] + (float)BD(e)->stPoundWaveOffsetX, o[1], o[2] };
}

// Rectangle.GetRandom (whole numbers, inclusive)
static Vec3 stRectRandom(Scene* s, const char* site, Rect r)
{
	float x = (float)sceneRandomInt(s, site, r.x, r.x + r.w);
	float y = (float)sceneRandomInt(s, site, r.y, r.y + r.h);
	return (Vec3){ x, y, 0 };
}

static void stSelectMaraPalmsPosition(Enemy* e, Scene* s)
{
	const LvlBoss* d = BD(e);
	Rect r = rectOffset(d->stMaraPalmsAttackArea, (int)d->stAttackOriginPosition[0], (int)d->stAttackOriginPosition[1]);
	STS(e)->attackPosition = stRectRandom(s, "StatueOfTyranny.SelectMaraPalmsPosition", r);
}

// StatueOfTyranny.SelectTiaraAttackPosition: a player (at random) as its target, its laser that far ahead of them
static void stSelectTiaraAttackPosition(Enemy* e, Scene* s)
{
	StatueState* st = STS(e);
	const LvlBoss* d = BD(e);
	int list[SCENE_MAX_PLAYERS], n = 0;
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		if (p && !charIsDead(&p->c) && !p->c.cvt->isInStateKO(&p->c))
			list[n++] = i;
	}
	shuffleInts(s, "Helpers.Shuffle", list, n);
	if (n > 0)
		setTarget(e, s, s->players[list[0]]);
	Rect r = rectOffset(d->stTiaraAttackArea, (int)d->stAttackOriginPosition[0], (int)d->stAttackOriginPosition[1]);
	if (e->target) {
		float ox = (float)sceneRandomInt(s, "StatueOfTyranny.SelectTiaraAttackPosition", (int)d->stTiaraRandomOffset.min, (int)d->stTiaraRandomOffset.max);
		float oy = (float)sceneRandomInt(s, "StatueOfTyranny.SelectTiaraAttackPosition", (int)d->stTiaraRandomOffset.min, (int)d->stTiaraRandomOffset.max);
		float x = e->target->c.obj.pos.x + 1.0f * (float)d->stTiaraLaserDistance + ox;
		float y = e->target->c.obj.pos.y + 0.0f * (float)d->stTiaraLaserDistance + oy;
		if (x < (float)r.x)
			x = (float)r.x;
		else if (x > (float)(r.x + r.w))
			x = (float)(r.x + r.w);
		if (y < (float)r.y)
			y = (float)r.y;
		else if (y > (float)(r.y + r.h))
			y = (float)(r.y + r.h);
		st->attackPosition = (Vec3){ x, y, 0 };
	} else {
		st->attackPosition = stRectRandom(s, "StatueOfTyranny.SelectTiaraAttackPosition", r);
	}
}

static void stStartAction(Enemy* e, Scene* s, int action)
{
	StatueState* st = STS(e);
	st->actionNext = ST_ACTION_COUNT;
	st->actionCurrent = action;
	switch (action) {
	case ST_ACTION_POUND_WAVE:
		stSelectPoundWavePosition(e);
		st->moveToAttackNextState = ST_POUND_WAVE;
		changeState(e, s, ST_MOVE_TO_ATTACK_POSITION);
		break;
	case ST_ACTION_TIARA_LASER:
		st->tiaraLaserCounter = 0;
		stSelectTiaraAttackPosition(e, s);
		st->moveToAttackNextState = ST_TIARA_LASER;
		changeState(e, s, ST_MOVE_TO_ATTACK_POSITION);
		break;
	case ST_ACTION_MARA_PALMS:
		stSelectMaraPalmsPosition(e, s);
		st->moveToAttackNextState = ST_MARA_PALMS;
		changeState(e, s, ST_MOVE_TO_ATTACK_POSITION);
		break;
	case ST_ACTION_BALLISTIC_SCREAM:
		changeState(e, s, ST_PRE_BALLISTIC_SCREAM);
		break;
	case ST_ACTION_SLEEP_MODE:
		changeState(e, s, ST_SLEEP_MODE);
		break;
	}
}

// StatueOfTyranny.SelectAttack
static void statueSelectAttack(Enemy* e, Scene* s)
{
	if (!canDoBehavior(e))
		return;
	stSelectNextAction(e, s);
	stStartAction(e, s, STS(e)->actionNext);
}

// StatueOfTyranny.OnAttackEnd (true: handled; Enemy's otherwise: idle)
static bool statueOnAttackEnd(Enemy* e, Scene* s)
{
	StatueState* st = STS(e);
	if (e->c.stateChanged)
		return true;
	const AttackStats* cur = e->c.currentAttack;
	if (cur == st->ballisticScreamAttack) {
		changeState(e, s, ST_PRE_SLEEP_MODE);
	} else if (cur == st->tiaraLaserAttack) {
		st->tiaraLaserCounter++;
		if (st->tiaraLaserCounter < BD(e)->stTiaraLaserRepeatCount) {
			stSelectTiaraAttackPosition(e, s);
			st->moveToAttackNextState = ST_TIARA_LASER;
			changeState(e, s, ST_MOVE_TO_ATTACK_POSITION);
		} else {
			changeState(e, s, ST_RETURN_FROM_ATTACK_POSITION);
		}
	} else {
		changeState(e, s, ENEMY_IDLE);
	}
	return true;
}

// Boss.CanUpdateSummons (the statue's: only asleep, a moment in)
static bool statueCanUpdateSummons(const Enemy* e) { return e->c.state == ST_SLEEP_MODE && e->c.localTimer >= BD(e)->stSleepSummonDelay; }

static bool stAnimIsAttack(const Enemy* e, const AttackStats* a)
{
	return a && ((a->anim[0] && animIs(e, a->anim)) || (a->animLoop[0] && animIs(e, a->animLoop)) ||
	             (a->animRecovery[0] && animIs(e, a->animRecovery)));
}

static void stStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	baseStateIdle(e, s, step, dt); // (Enemy.StateIdle)
	if (step == STEP_TICK) { // (Boss.StateIdle; ShouldFaceTargetOnIdle: its facing never changes)
		if (!c->turningAround)
			bossUpdateTarget(e, s);
		if (statueTryStartAttack(e, s))
			statueSelectAttack(e, s);
	} else if (step == STEP_CONSTRUCTOR) {
		charResetSpeed(c);
	}
}

static void stStatePoundWave(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = st->poundWaveAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = (st->poundWaveAttack ? animDurationByName(e, st->poundWaveAttack->animLoop) : 0) * (float)stPoundWaveRepeatCount(e);
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		stFXSet(st, d->stFXGroundPoundStartAnim);
		animatorReplay(&st->specialFX);
		break;
	case STEP_TICK:
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		if (st->specialFX.finished)
			st->specialFX.visible = false;
		break;
	case STEP_DESTRUCTOR:
		charSetAnimationSpeed(c, 1);
		st->specialFX.visible = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Its slide to an attack position (a nudge back, the slide, a little bounce)
static Vec3 stSlide(Vec3 from, Vec3 to, float t, float antic, float slide, float bounce)
{
	Vec3 v = normalized3((Vec3){ to.x - from.x, to.y - from.y, to.z - from.z });
	Vec3 a = { from.x + 2.0f * v.x, from.y + 2.0f * v.y, from.z + 2.0f * v.z };
	Vec3 b = { to.x + 2.0f * v.x, to.y + 2.0f * v.y, to.z + 2.0f * v.z };
	float num = sineInOut(clamp01(t / antic));
	float num2 = sineInOut(clamp01((t - antic) / slide));
	float num3 = sineInOut(clamp01((t - antic - slide) / bounce));
	Vec3 l = lerp3(a, b, num2);
	Vec3 r = { l.x - 2.0f * v.x * (1.0f - num), l.y - 2.0f * v.y * (1.0f - num), l.z - 2.0f * v.z * (1.0f - num) };
	return (Vec3){ r.x - 2.0f * v.x * num3, r.y - 2.0f * v.y * num3, r.z - 2.0f * v.z * num3 };
}

static float stSlideDone(float t, float antic, float slide, float bounce)
{
	return sineInOut(clamp01((t - antic - slide) / bounce));
}

static void stStateMoveToAttackPosition(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->localTimer = 0;
		st->moveToAttackSourcePosition = c->obj.pos;
		if (st->moveToAttackNextState == ST_TIARA_LASER) {
			if (!stAnimIsAttack(e, st->tiaraLaserAttack))
				play(e, d->stTiaraLaserStartAnim);
		} else if (!animIs(e, getIdleAnim(c))) {
			play(e, getIdleAnim(c));
		}
		break;
	case STEP_TICK: {
		c->localTimer += dt;
		float a = d->stTiaraSlideAnticDuration, sl = d->stTiaraPreSlideDuration, b = d->stTiaraSlideBounceDuration;
		stSetPosition(e, s, stSlide(st->moveToAttackSourcePosition, st->attackPosition, c->localTimer, a, sl, b));
		if (stSlideDone(c->localTimer, a, sl, b) >= 1)
			changeState(e, s, st->moveToAttackNextState);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->nextState != ENEMY_KO)
			stSetPosition(e, s, st->attackPosition);
		break;
	}
}

static void stStateTiaraLaser(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = st->tiaraLaserAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = st->tiaraLaserAttack ? animDurationByName(e, st->tiaraLaserAttack->animLoop) : 0;
		break;
	case STEP_TICK:
		if (st->specialFX.visible && st->specialFX.finished)
			st->specialFX.visible = false;
		break;
	case STEP_DESTRUCTOR:
		st->specialFX.visible = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void stStateReturnFromAttackPosition(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	Vec3 origin = v3(d->stAttackOriginPosition);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->localTimer = 0;
		stSetPosition(e, s, st->attackPosition);
		if (stAnimIsAttack(e, st->tiaraLaserAttack))
			play(e, d->stTiaraLaserEndAnim);
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		break;
	case STEP_TICK: {
		if (c->anim.finished && !animIs(e, c->cls->idleAnim))
			play(e, c->cls->idleAnim);
		c->localTimer += dt;
		// (the bounce first here, the nudge at its end)
		Vec3 v = normalized3((Vec3){ origin.x - st->attackPosition.x, origin.y - st->attackPosition.y, origin.z - st->attackPosition.z });
		Vec3 a = { st->attackPosition.x + 2.0f * v.x, st->attackPosition.y + 2.0f * v.y, st->attackPosition.z + 2.0f * v.z };
		Vec3 b = { origin.x + 2.0f * v.x, origin.y + 2.0f * v.y, origin.z + 2.0f * v.z };
		float an = d->stTiaraSlideAnticDuration, ps = d->stTiaraPostSlideDuration, bo = d->stTiaraSlideBounceDuration;
		float num = sineInOut(clamp01(c->localTimer / an));
		float num2 = sineInOut(clamp01((c->localTimer - an) / ps));
		float num3 = sineInOut(clamp01((c->localTimer - an - ps) / bo));
		Vec3 l = lerp3(a, b, num2);
		Vec3 r = { l.x - 2.0f * v.x * (1.0f - num), l.y - 2.0f * v.y * (1.0f - num), l.z - 2.0f * v.z * (1.0f - num) };
		stSetPosition(e, s, (Vec3){ r.x - 2.0f * v.x * num3, r.y - 2.0f * v.y * num3, r.z - 2.0f * v.z * num3 });
		if (num3 >= 1)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->nextState != ENEMY_KO)
			stSetPosition(e, s, origin);
		charSetAnimationSpeed(c, 1);
		break;
	}
}

static void stStateMaraPalms(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = st->maraPalmsAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = (st->maraPalmsAttack ? animDurationByName(e, st->maraPalmsAttack->animLoop) : 0) * (float)stMaraPalmsRepeatCount(e);
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		break;
	case STEP_TICK:
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		break;
	case STEP_DESTRUCTOR:
		charSetAnimationSpeed(c, 1);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Its slide out (a nudge, then off to the right by a screen) and back in to `to` (braking), from `from`; true once in
static bool stSlideOutIn(Enemy* e, Scene* s, Vec3 from, Vec3 to, bool* in)
{
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	const Vec3 ANTIC = { -12, 0, -2 }, BRAKE = { -8, 0, 0 };
	Vec3 a = { from.x + ANTIC.x, from.y + ANTIC.y, from.z + ANTIC.z };
	Vec3 out = { a.x + ST_GAME_RESOLUTION_X * 1.0f, a.y + ST_GAME_RESOLUTION_X * 0.0f, a.z + ST_GAME_RESOLUTION_X * 0.0f };
	float num = sineInOut(clamp01(c->localTimer / d->stBallisticSlideOutAnticDuration));
	float num2 = sineIn(clamp01((c->localTimer - d->stBallisticSlideOutAnticDuration) / d->stBallisticSlideOutDuration));
	*in = false;
	if (num2 >= 1) {
		*in = true;
		Vec3 b = { to.x + BRAKE.x, to.y + BRAKE.y, to.z + BRAKE.z };
		Vec3 b2 = { b.x + ST_GAME_RESOLUTION_X * 1.0f, b.y + ST_GAME_RESOLUTION_X * 0.0f, b.z + ST_GAME_RESOLUTION_X * 0.0f };
		float num3 = sineOut(clamp01((c->localTimer - d->stBallisticSlideOutDuration) / d->stBallisticSlideInDuration));
		float num4 = sineInOut(clamp01((c->localTimer - d->stBallisticSlideOutDuration - d->stBallisticSlideInDuration) /
		                               d->stBallisticSlideInBrakeDuration));
		Vec3 l = lerp3(b2, b, num3);
		stSetPosition(e, s, (Vec3){ l.x - BRAKE.x * num4, l.y - BRAKE.y * num4, l.z - BRAKE.z * num4 });
		return num4 >= 1;
	}
	Vec3 l = lerp3(a, out, num2);
	stSetPosition(e, s, (Vec3){ l.x - ANTIC.x * (1.0f - num), l.y - ANTIC.y * (1.0f - num), l.z - ANTIC.z * (1.0f - num) });
	return false;
}

static void stStatePreBallisticScream(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		play(e, d->stBallisticScreamMoveOutAnim);
		st->moveToAttackSourcePosition = c->obj.pos;
		const float* o = d->stAttackOriginPosition, *b = d->stBallisticScreamOffset;
		int r = sceneRandomInt(s, "StatueOfTyranny.StatePreBallisticScream", (int)d->stBallisticScreamRandomOffset.min,
		                       (int)d->stBallisticScreamRandomOffset.max);
		Vec3 v = { o[0] + b[0], o[1] + b[1], o[2] + b[2] };
		st->attackPosition = (Vec3){ v.x + 0.0f * (float)r, v.y + 1.0f * (float)r, v.z + 0.0f * (float)r };
		c->localTimer = 0.0f - d->stBallisticSlideOutDelay;
		break;
	}
	case STEP_TICK: {
		c->localTimer += dt;
		bool in;
		bool done;
		// (in: its scream's animation, paused until it's back)
		const Vec3 ANTIC = { -12, 0, -2 };
		Vec3 a = { st->moveToAttackSourcePosition.x + ANTIC.x, st->moveToAttackSourcePosition.y + ANTIC.y, st->moveToAttackSourcePosition.z + ANTIC.z };
		(void)a;
		float num2 = sineIn(clamp01((c->localTimer - d->stBallisticSlideOutAnticDuration) / d->stBallisticSlideOutDuration));
		if (num2 >= 1 && st->ballisticScreamAttack && !animIs(e, st->ballisticScreamAttack->anim)) {
			play(e, st->ballisticScreamAttack->anim);
			charSetPaused(c, true);
		}
		done = stSlideOutIn(e, s, st->moveToAttackSourcePosition, st->attackPosition, &in);
		if (done)
			changeState(e, s, ST_BALLISTIC_SCREAM);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->nextState != ENEMY_KO)
			stSetPosition(e, s, st->attackPosition);
		break;
	}
}

static void stStateBallisticScream(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = st->ballisticScreamAttack;
		charSetPaused(c, false);
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = d->stBallisticScreamHoldDuration;
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		st->kickbackActive = false;
		c->localTimer = 0;
		break;
	case STEP_TICK: {
		if (st->kickbackActive)
			c->localTimer += dt;
		float num = sineInOut(clamp01(c->localTimer / d->stBallisticKickbackDuration));
		float num2 = sineInOut(clamp01((c->localTimer - d->stBallisticKickbackDuration - d->stBallisticKickbackRecoveryDelay) /
		                               d->stBallisticKickbackRecoveryDelay));
		float k = num - num2;
		stSetPosition(e, s, (Vec3){ st->attackPosition.x + 12.0f * k, st->attackPosition.y + 0.0f * k, st->attackPosition.z + 0.0f * k });
		charSetAnimationSpeed(c, isEnraged(e) ? d->enragedMovementSpeedFactor : 1.0f);
		const AttackStats* cur = c->currentAttack;
		if (cur && animIs(e, cur->animLoop)) {
			if (!st->specialFX.visible)
				stFXSet(st, d->stFXBallisticScreamStartAnim);
		} else if (cur && animIs(e, cur->animRecovery)) {
			stFXSet(st, d->stFXBallisticScreamEndAnim);
		}
		if (st->specialFX.visible) {
			if (stFXIs(st, d->stFXBallisticScreamStartAnim) && st->specialFX.finished)
				stFXSet(st, d->stFXBallisticScreamLoopAnim);
			else if (stFXIs(st, d->stFXBallisticScreamEndAnim) && st->specialFX.finished)
				st->specialFX.visible = false;
		}
		break;
	}
	case STEP_DESTRUCTOR:
		charSetAnimationSpeed(c, 1);
		st->specialFX.visible = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void stStatePreSleepMode(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, d->stBallisticScreamShutDownAnim);
		if (st->antenna.set)
			animatorSetAnim(&st->antenna, animFind(st->antenna.set, d->stAntennaShutDownAnim));
		break;
	case STEP_TICK:
		if (c->anim.finished)
			changeState(e, s, ST_SLEEP_MODE);
		break;
	}
}

static void stStateSleepMode(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	Vec3 to = { d->stAttackOriginPosition[0] + d->stSleepModeOffset[0], d->stAttackOriginPosition[1] + d->stSleepModeOffset[1],
	            d->stAttackOriginPosition[2] + d->stSleepModeOffset[2] };
	switch (step) {
	case STEP_CONSTRUCTOR:
		B(e)->summonCooldownTimer = 0;
		play(e, d->stBallisticScreamSleepAnim);
		c->localTimer = 0;
		st->attackPosition = c->obj.pos;
		break;
	case STEP_TICK: {
		c->localTimer += dt;
		float num = sineOut(clamp01(c->localTimer / 1.5f));
		stSetPosition(e, s, lerp3(st->attackPosition, to, num));
		if (num >= 1 && c->localTimer >= stSleepModeDuration(e))
			changeState(e, s, ST_POST_SLEEP_MODE);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->nextState != ENEMY_KO)
			stSetPosition(e, s, to);
		break;
	}
}

static void stStatePostSleepMode(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	Vec3 origin = v3(d->stAttackOriginPosition);
	Vec3 sleep = { origin.x + d->stSleepModeOffset[0], origin.y + d->stSleepModeOffset[1], origin.z + d->stSleepModeOffset[2] };
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, d->stBallisticScreamStartOverAnim);
		if (st->antenna.set)
			animatorSetAnim(&st->antenna, animFind(st->antenna.set, d->stAntennaStartOverAnim));
		c->localTimer = 0.0f - d->stBallisticSlideOutDelay;
		st->slideTransitionActive = false;
		stSetPosition(e, s, sleep);
		break;
	case STEP_TICK: {
		if (c->anim.finished)
			st->slideTransitionActive = true;
		if (!st->slideTransitionActive)
			break;
		c->localTimer += dt;
		float num2 = sineIn(clamp01((c->localTimer - d->stBallisticSlideOutAnticDuration) / d->stBallisticSlideOutDuration));
		if (num2 >= 1 && !animIs(e, c->cls->idleAnim))
			play(e, c->cls->idleAnim);
		bool in;
		if (stSlideOutIn(e, s, sleep, origin, &in))
			changeState(e, s, ENEMY_IDLE);
		break;
	}
	case STEP_DESTRUCTOR:
		if (c->nextState != ENEMY_KO)
			stSetPosition(e, s, origin);
		break;
	}
}

// StatueOfTyranny.StateKO (before Boss's): knocked out mid-scream, it falls asleep as it is
static void stStateKO(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	Character* c = C(e);
	if (step == STEP_CONSTRUCTOR) {
		st->specialFX.visible = false;
		st->deathWasBallistic = false;
		uint8_t prev = c->previousState;
		if ((unsigned)(prev - 25) <= 4u) {
			if (animIs(e, c->cls->idleAnim)) {
				st->deathWasBallistic = false;
			} else {
				if (stAnimIsAttack(e, st->ballisticScreamAttack))
					play(e, BD(e)->stBallisticScreamSleepAnim);
				st->deathWasBallistic = true;
				snprintf(st->deathBallisticAnim, sizeof(st->deathBallisticAnim), "%s", animName(e));
			}
		}
	}
	bossStateKO(e, s, step, dt);
}

// StatueOfTyranny.BossDeathStateStaggering: it slides back to the arena's middle and shakes (or slides off asleep first)
static bool statueDeathStaggering(Enemy* e, Scene* s, int step, float dt)
{
	StatueState* st = STS(e);
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->anim.playSpeed = 3;
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		charResetSpeed(c);
		b->deathShakeTimer = 0;
		if (st->deathWasBallistic) {
			if (st->deathBallisticAnim[0])
				play(e, st->deathBallisticAnim);
		} else {
			play(e, "KO");
			st->antenna.visible = false;
			scenePlaySound(s, d->bossDeathStaggerStartSound);
			charStartShake(c, d->bossDeathShakeDuration, d->bossDeathShakeFrequency, d->bossDeathShakeAmplitude);
			b->deathShakeTimer = d->bossDeathShakeDuration;
		}
		charStopBodyAttack(c);
		st->moveToAttackSourcePosition = c->obj.pos;
		{
			Rect r = rectOffset(d->stTiaraAttackArea, (int)d->stAttackOriginPosition[0], (int)d->stAttackOriginPosition[1]);
			st->attackPosition = (Vec3){ (float)(r.x + r.w / 2), (float)(r.y + r.h / 2), 0 }; // (Rectangle.Center)
		}
		c->localTimer = 0;
		break;
	case STEP_TICK:
		c->localTimer += dt;
		if (st->deathWasBallistic) {
			const Vec3 ANTIC = { -12, 0, -2 };
			Vec3 a = { st->moveToAttackSourcePosition.x + ANTIC.x, st->moveToAttackSourcePosition.y + ANTIC.y, st->moveToAttackSourcePosition.z + ANTIC.z };
			Vec3 out = { a.x + ST_GAME_RESOLUTION_X * 1.0f, a.y + ST_GAME_RESOLUTION_X * 0.0f, a.z + ST_GAME_RESOLUTION_X * 0.0f };
			float num = sineInOut(clamp01(c->localTimer / d->stBallisticSlideOutAnticDuration));
			float num2 = sineIn(clamp01((c->localTimer - d->stBallisticSlideOutAnticDuration) / d->stBallisticDeathSlideOutDuration));
			if (num2 >= 1 || !c->obj.visibleOnScreen) {
				st->deathWasBallistic = false;
				play(e, "KO");
				st->antenna.visible = false;
				scenePlaySound(s, d->bossDeathStaggerStartSound);
				charStartShake(c, d->bossDeathShakeDuration, d->bossDeathShakeFrequency, d->bossDeathShakeAmplitude);
				b->deathShakeTimer = d->bossDeathShakeDuration;
				stSetPosition(e, s, out);
				st->moveToAttackSourcePosition = c->obj.pos;
				c->localTimer = 0;
			} else {
				Vec3 l = lerp3(a, out, num2);
				stSetPosition(e, s, (Vec3){ l.x - ANTIC.x * (1.0f - num), l.y - ANTIC.y * (1.0f - num), l.z - ANTIC.z * (1.0f - num) });
			}
		} else {
			float an = d->stTiaraSlideAnticDuration, ps = d->stTiaraPreSlideDuration, bo = d->stTiaraSlideBounceDuration;
			stSetPosition(e, s, stSlide(st->moveToAttackSourcePosition, st->attackPosition, c->localTimer, an, ps, bo));
			b->deathShakeTimer -= dt;
			if (b->deathShakeTimer <= 0 && stSlideDone(c->localTimer, an, ps, bo) >= 1)
				bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopShake(c);
		break;
	}
	return true;
}

// The statue's states (true: handled)
static bool statueRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:                     stStateIdle(e, s, step, dt); return true;
	case ENEMY_KO:                       stStateKO(e, s, step, dt); return true;
	case ST_POUND_WAVE:                  stStatePoundWave(e, s, step, dt); return true;
	case ST_MOVE_TO_ATTACK_POSITION:     stStateMoveToAttackPosition(e, s, step, dt); return true;
	case ST_TIARA_LASER:                 stStateTiaraLaser(e, s, step, dt); return true;
	case ST_RETURN_FROM_ATTACK_POSITION: stStateReturnFromAttackPosition(e, s, step, dt); return true;
	case ST_MARA_PALMS:                  stStateMaraPalms(e, s, step, dt); return true;
	case ST_PRE_BALLISTIC_SCREAM:        stStatePreBallisticScream(e, s, step, dt); return true;
	case ST_BALLISTIC_SCREAM:            stStateBallisticScream(e, s, step, dt); return true;
	case ST_PRE_SLEEP_MODE:              stStatePreSleepMode(e, s, step, dt); return true;
	case ST_SLEEP_MODE:                  stStateSleepMode(e, s, step, dt); return true;
	case ST_POST_SLEEP_MODE:             stStatePostSleepMode(e, s, step, dt); return true;
	}
	return false;
}

// Drawing: the statue's layers (back arm, Krang, antenna, effect, front arm) and where they are
// StatueOfTyranny.RenderShadow's base shadow: only through its Tiara Laser (and its moves to and from it)
bool enemyStatueBodyShadow(const Enemy* e)
{
	if (!isStatue(e))
		return true;
	uint8_t s = e->c.state;
	return s == ST_TIARA_LASER || ((s == ST_MOVE_TO_ATTACK_POSITION || s == ST_RETURN_FROM_ATTACK_POSITION) &&
	                               e->boss->statue->moveToAttackNextState == ST_TIARA_LASER);
}

const Animator* enemyStatueLayer(const Enemy* e, int i, float* x, float* y, float* z)
{
	if (!isStatue(e))
		return NULL;
	const StatueState* st = e->boss->statue;
	switch (i) {
	case 0: *x = st->bgArmPos.x; *y = st->bgArmPos.y; *z = st->bgArmPos.z; return &st->bgArm;
	case 1: *x = st->krangPos[0]; *y = e->c.obj.pos.y; *z = e->c.obj.pos.y - st->krangPos[1]; return st->krang.set ? &st->krang : NULL;
	case 2: *x = st->antennaPos[0]; *y = e->c.obj.pos.y; *z = e->c.obj.pos.y - st->antennaPos[1]; return st->antenna.set ? &st->antenna : NULL;
	case 3: *x = st->fxPos[0]; *y = e->c.obj.pos.y; *z = e->c.obj.pos.y - st->fxPos[1]; return st->specialFX.set ? &st->specialFX : NULL;
	case 4: *x = st->fgArmPos.x; *y = st->fgArmPos.y; *z = st->fgArmPos.z; return &st->fgArm;
	}
	return NULL;
}
