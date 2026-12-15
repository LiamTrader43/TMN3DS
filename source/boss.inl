// Bosses: Boss, BossHenchman, Bebop and Rocksteady, with the LargeRoamer that moves a henchman around while it waits to attack.
// Included at the end of enemy.c (bosses are Enemies, not EnemySpawns: they use Enemy's states and helpers).

#define BOSS_MAX_SUMMONS 16
#define TEMPESTRA_MAX_ZAP_VICTIMS 8

enum { BOSS_INTRO = 18, BOSS_OUTRO, HENCH_ROAMING, HENCH_TAUNT, HENCH_HOP, HENCH_STANDARD_ATTACK, HENCH_CHARGE,
       HENCH_CHARGE_BOUNCE, HENCH_CHARGE_BACKFIRE, HENCH_FRIENDLY_FIRE, BEBOP_BLAST, BEBOP_LASER_FRENZY };
// Rocksteady's own states (the same numbers as Bebop's)
enum { ROCKSTEADY_BLAST = 28, ROCKSTEADY_GRENADE_RAIN };
enum { BOSS_DEATH_NOT_DEAD, BOSS_DEATH_STAGGERING, BOSS_DEATH_FALLING, BOSS_DEATH_POST_WAIT };
enum { PATTERN_ROAM, PATTERN_SPECIAL_ATTACK, PATTERN_SUPER_SPECIAL_ATTACK };
enum { ACTION_NONE, ACTION_TAUNT, ACTION_CHARGE, ACTION_STANDARD_ATTACK, ACTION_BLAST, ACTION_LASER_FRENZY,
       ACTION_BEBOP_ROCKSTEADY_CHARGE };
#define ACTION_GRENADE_RAIN 5 // (Rocksteady's action 5)
#define BLAST_STEP_COUNT    3 // Rocksteady.BLAST_STEP_COUNT

#define FAR_HOP_DISTANCE_SQUARED       57600.0f
#define FAR_HOP_DURATION_SCALE_FACTOR  1.25f
#define FAR_HOP_INTENSITY_SCALE_FACTOR 1.5f
#define GRUDGE_ATTACK_COOLDOWN         0.3f
#define PLAYFIELD_FLAG_AI              0x0002
#define PLAYFIELD_FLAG_FALLTHRU        0x0008
#define PLAYFIELD_FLAG_MODIFY_SPEED    0x0010
#define PLAYFIELD_FLAG_QUICKSAND       0x0040
#define PLAYFIELD_FLAG_FLOOR           0x0100

// LargeRoamer: where a henchman (or a Knucklehead) paces while it waits, and the combat ring slots it heads for.
typedef struct LargeRoamer {
	float           retargetPlayerTimer, retargetSlotTimer, retargetPositionTimer;
	float           retargetPlayerDelay, retargetSlotDelay, retargetPositionDelay;
	Rect            pacingArea;
	bool            facePlayer;
	CombatRingSlot* previousValidSlot, *standstillSlot;
	float           standstillPos[2];
	float           standstillPositionRefreshTimer, standstillDetectionTimer, standstillActiveTimer;
	bool            attackReady;
	float           timer;
	int             slotsToAcquire;
} LargeRoamer;

// SplinePositionTween
typedef struct {
	Vec3  start, end, control, pos;
	float timer, duration, progress;
} SplineTween;

struct BossState {
	const LvlBoss*     d;
	const AttackStats* standardAttack, *chargeAttack, *blastAttack, *laserFrenzyAttack;

	// Boss
	uint8_t      deathState;
	bool         deathLanded;
	int          deathBounceCounter;
	float        deathShakeTimer, deathWaitTimer;
	bool         cleanupApplied, postDeathApplied;
	bool         shouldPlayKOVO;
	bool         hudStarted; // (StopIntro has sent the HUD its boss bar: drawing only)
	bool         hudGaugeHidden; // (message 80, GaugeHide: Krang's bar gone after his KO; drawing only)
	int          summonOptions[8], summonOptionCount, summonIndex;
	float        summonHPRatio, summonCooldownTimer;
	bool         summonOnceCompleted;
	SceneObject* activeSummons[BOSS_MAX_SUMMONS];
	int          activeSummonCount;
	bool         sentCompletionScreenRequest;

	// BossHenchman
	int         currentPattern;
	bool        isHop3D, hopFinished;
	uint8_t     hopNextAction;
	SplineTween hop;
	int         grudgeHitReceivedCount;
	float       grudgeTimer;
	bool        grudgeReactionActive, lastIsGrudgeReactionAvailable;
	float       reactionCooldownTimer, proximityActivateTimer, proximityClearTimer;
	bool        proximityReactionReady;
	Player*     proximityNearby[SCENE_MAX_PLAYERS];
	int         proximityNearbyCount;
	float       tauntCooldownTimer, tauntReadyTimer, friendlyDamageInvulnerabilityTimer;
	bool        chargePreventUpdateTarget;
	bool        teamUpPreparing;
	uint8_t     teamUpLeaderState, teamUpAssistAction, teamUpLeaderFallbackState;
	Enemy*      teamUpAssistant;
	float       teamUpWaitTimer;
	Enemy*      partner;            // Dirtbag's Groundchuck, Groundchuck's Dirtbag
	struct WingnutState* wing;      // Wingnut's own (wingnut.inl)
	struct LeatherheadState* lh;    // Leatherhead's own (leatherhead.inl)
	struct MetalheadState* mh;      // Metalhead's own (metalhead.inl)
	struct ZoraxState* zx;          // Zorax's own (zorax.inl)
	struct BaxterState* bx;         // Baxter's own (baxter.inl)
	struct TraagState* traag;       // General Traag's own (traag.inl)
	struct ChromeDomeState* cd;     // Chrome Dome's own (chromedome.inl)
	struct SlashState* slash;       // Slash's own (slash.inl)
	struct KrangState* krang;       // Krang's own (krang.inl)
	struct ShredderState* shredder; // Shredder's own (shredder.inl)
	struct StatueState* statue;     // the Statue of Tyranny's own (statue.inl)
	struct SuperShredderState* ss;  // Super Shredder's own (supershredder.inl)
	// Dirtbag
	float       digNPokeRetargetDelay, digNPokeTimer;
	int         digNPokeAttackCount;
	float       digNPokeTargetDirection[2];
	// Groundchuck
	float       rocketHornTeamDelayTimer, chargeTimer;
	bool        chargeFaceUp;
	// RatKing (ratking.inl)
	float       ratSpawningTimer, ratRecoveryTimer, grabRecoveryTimer;
	bool        ratSpawned, checkGrab, hasGrabbedPlayer, ratKingSkipOutcome;
	int         swingCount;
	Player*     ratGrabTarget, *playerToThrowTo;
	int         piedPiperPattern;
	Vec3        piedPiperSpawnPosition, piedPiperSpawnPosition2, piedPiperSavedPosition;
	float       piedPiperSpawnDepthTop, piedPiperSpawnDepthHeight;
	bool        piedPiperRatSpawnLeft, piedPiperBlocksDoubleSpawn;
	int         piedPiperExtraRatCountToSpawn;
	float       piedPiperExtraRatToSpawnTimer, piedPiperSpawnTimer, piedPiperTimer, piedPiperCooldownTimer;
	float       piedPiperCurveTimer, piedPiperBlocksTimer;
	struct FX*  piedPiperFluteFX;
	Enemy*      piedPiperRats[128];
	int         piedPiperRatCount;
	uint32_t    ratSnapshotSerial;
	bool        ratSnapshotValid;
	Enemy*      ratSnapshot[160];
	int         ratSnapshotCount;
	int         standardAttackCount, specialAttacksCompleted, specialAttackRepeatCounter;
	int         superSpecialRequirements[16], superSpecialRequirementCount; // (_superSpecialAttackRequirementRandomValues)
	uint8_t     specialCurrent, specialRandomPrevious;
	int         specialRandomDuplicateCounter;
	float       stateTimeElapsed;
	LargeRoamer roamer;
	// Tokka, Rahzar, Tempestra (tempestra.inl): their specials' timers; Tempestra's virtual mode, her zap (its
	// ring, its damage, who it hit lately)
	bool        hasComputedMaxHP;
	float       smellyStunTimer, chargeDelayTimer, burpDelayTimer;
	bool        isInVirtualMode;
	float       zapTimer;
	struct FX*  zapRingFX;
	DamageInfo  zapDamage;
	SceneObject* zapVictims[TEMPESTRA_MAX_ZAP_VICTIMS];
	float       zapVictimTimers[TEMPESTRA_MAX_ZAP_VICTIMS];
	int         zapVictimCount;

	// Bebop
	Animator blastFX;
	bool     hasBlastFX;
	int      blastFXCharging;
	float    laserFrenzyShotDirection;
	float    blastStartPosition[2];

	// Rocksteady (its blast's first attack is blastAttack, its grenade rain laserFrenzyAttack)
	bool               isRocksteady;
	const AttackStats* blastMidAttack, *blastLastAttack;
	float              blastStartCorner[2], blastEndCorner[2];
	int                blastIndex;
	bool               gunDrawn;

	// Tenderizer
	bool               isTenderizer;
	const AttackStats* bodyAttack, *machineGunAttack, *dynamiteAttack, *rollOverAttack;
	Animator           passenger;           // its gunner (on its own set)
	Vec3               tempPositionStart, tempPositionEnd;
	int                tempLoopCount;
	bool               introStarted;
	float              deathTimer;
	ParticleFX*        deathFX;
	int                roamIndex;
	bool               roamReverse;
	float              moveStart[2], moveEnd[2], moveDir[2];
	uint8_t            moveNextAction;
	int                dynamiteCounter, dynamitePositionCount;
	float              dynamitePositions[3][2];
	int                outControlPositionIndex, outOfControlStepCounter;
	bool               outOfControlDecelerating, outOfControlActive;
	float              rollOverDirection[2];
	int                rollOverBounceCount;
	float              fadeBGTimer, roamCounterZoneX, midcutsceneTimer, midcutsceneShakeTimer;
	ParticleFX*        dust[3];
	bool               hasDust;
};

static bool isTenderizer(const Enemy* e);
static bool tenderizerRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool tenderizerStartAction(Enemy* e, Scene* s, uint8_t action);
static void tenderizerSelectSpecial(Enemy* e, Scene* s);
static bool tenderizerOnAttackEnd(Enemy* e, Scene* s);
static bool tenderizerDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void tenderizerTick(Enemy* e, Scene* s, float dt);
static void tenderizerReset(Enemy* e, Scene* s);
static bool tenderizerReactionsAvailable(const Enemy* e);
static void tenderizerSetup(Enemy* e, const AttackList* attacks);
static void tenderizerShoot(Enemy* e, Scene* s, const AttackStats* pa);

static bool isBoss(const Enemy* e) { return e->boss != NULL; }
static bool isDuo(const Enemy* e);
static bool isDirtbag(const Enemy* e);
static bool isGroundchuck(const Enemy* e);
static void duoSelectSpecial(Enemy* e, Scene* s);
static void duoStartAction(Enemy* e, Scene* s, uint8_t action);
static void duoStartGrudgeReaction(Enemy* e, Scene* s);
static bool updateTeamUp(Enemy* e, Scene* s, float dt);
static void duoReset(Enemy* e, Scene* s);
static void resetTeamUp(struct BossState* b);
static bool dirtbagRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool groundchuckRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void groundchuckOnChargeHitWall(Enemy* e);
static bool groundchuckShoot(Enemy* e, Scene* s, const AttackStats* pa);
static bool isTokka(const Enemy* e);
static bool isRahzar(const Enemy* e);
static bool isTempestra(const Enemy* e);
static bool isTempestraBoss(const Enemy* e);
static bool isBossDeathCounted(const Enemy* e);
static const char* tempestraIdleAnim(const Enemy* e);
static void tempestraBossReset(Enemy* e, Scene* s);
static void tempestraTick(Enemy* e, Scene* s);
static void tokkaOnChargeHitWall(Enemy* e);
static bool tempestraBossRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool tempestraDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void bossBaseStartAction(Enemy* e, Scene* s, uint8_t action);
static bool isRatKing(const Enemy* e);
static bool ratKingRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void ratKingSelectSpecial(Enemy* e, Scene* s);
static void ratKingStartGrudgeReaction(Enemy* e, Scene* s);
static bool ratKingStartAction(Enemy* e, Scene* s, uint8_t action);
static void ratKingOnHopEnd(Enemy* e, Scene* s);
static bool ratKingGrudgeReactionAllowed(const Enemy* e);
static void ratKingTick(Enemy* e, float dt);
static void ratKingReset(Enemy* e);
static void ratKingCleanupSpawnedObjects(Enemy* e, Scene* s, bool kill);
static void ratKingOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s);
static bool isRocksteady(const Enemy* e) { return e->boss && e->boss->isRocksteady; }
static bool isWingnut(const Enemy* e);
static void wingnutInit(Enemy* e);
static void wingnutReset(Enemy* e, Scene* s);
static void wingnutTick(Enemy* e, float dt);
static void wingnutSelectSpecial(Enemy* e, Scene* s);
static bool wingnutStartAction(Enemy* e, Scene* s, uint8_t action);
static bool wingnutTargetInAttackRange(Enemy* e, float rx, float ry);
static bool wingnutRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool wingnutDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool isBebop(const Enemy* e) { return e->boss && e->data->e.kind == ENEMY_BEBOP; }
// Bebop and Rocksteady, each with the other (when the scene has both) as its partner
static bool isBebopPair(const Enemy* e) { return isBebop(e) || isRocksteady(e); }
static float currentActionTimeEstimate(Enemy* e);
static void startTeamUpRequest(Enemy* e, uint8_t leaderState, Enemy* assistant, uint8_t assistAction, float wait,
                               uint8_t fallbackState);
static bool isMetalhead(const Enemy* e);
static void metalheadInit(Enemy* e);
static void metalheadReset(Enemy* e);
static void metalheadTick(Enemy* e);
static bool metalheadStartAction(Enemy* e, Scene* s, uint8_t action);
static bool metalheadOnHopEnd(Enemy* e, Scene* s);
static bool metalheadShoot(Enemy* e, Scene* s, const AttackStats* pa);
static void metalheadCleanupSpawnedObjects(Enemy* e, Scene* s, bool kill);
static bool metalheadRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool isZorax(const Enemy* e);
static void zoraxInit(Enemy* e);
static void zoraxReset(Enemy* e);
static void zoraxTick(Enemy* e, Scene* s, float dt);
static void zoraxSelectSpecial(Enemy* e);
static void zoraxStartSuperSpecial(Enemy* e, Scene* s);
static bool zoraxTryStartAttackFirst(const Enemy* e);
static bool zoraxSelectAttack(Enemy* e, Scene* s);
static bool zoraxStartAction(Enemy* e, Scene* s, uint8_t action);
static void zxStartSafetyReaction(Enemy* e, Scene* s);
static bool zoraxStopAction(Enemy* e);
static bool zoraxOnAttackEnd(Enemy* e, Scene* s);
static void zoraxTryTurnToFace(Enemy* e, Scene* s);
static bool zoraxShotDirection(Enemy* e, Scene* s, const AttackStats* pa, Vec3* dir);
static bool zoraxRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void zoraxCleanupSpawnedObjects(Enemy* e, Scene* s);
static bool isBaxter(const Enemy* e);
static void baxterInit(Enemy* e, const AttackList* attacks);
static void baxterReset(Enemy* e, Scene* s);
static void baxterTick(Enemy* e, float dt);
static void baxterSelectSpecial(Enemy* e);
static void baxterStartSuperSpecial(Enemy* e, Scene* s);
static bool baxterStartAction(Enemy* e, Scene* s, uint8_t action);
static void baxterStopAction(Enemy* e);
static bool baxterOnHurtEnd(Enemy* e, Scene* s);
static bool baxterOnAttackEnd(Enemy* e, Scene* s);
static bool baxterRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void baxterDeathStaggering(Enemy* e);
static bool isTraag(const Enemy* e);
static void traagInit(Enemy* e, const AttackList* attacks);
static void traagReset(Enemy* e, Scene* s);
static bool traagStartAction(Enemy* e, Scene* s, uint8_t action);
static void traagAfterStopAction(Enemy* e, bool wasSpecial);
static bool traagOnHopEnd(Enemy* e, Scene* s);
static bool traagStopHop(Enemy* e, Scene* s);
static bool traagRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static int poolFor(const Scene* s, int levelIndex);
static void shuffleInts(Scene* s, const char* site, int* list, int n);
static void cdInit(Enemy* e, const AttackList* attacks, const AnimSet* pov);
static void cdReset(Enemy* e, Scene* s);
static void cdTick(Enemy* e, float dt);
static bool cdChangePattern(Enemy* e, int pattern);
static bool cdStartAction(Enemy* e, Scene* s, uint8_t action);
static void cdAfterStartSpecial(Enemy* e);
static void cdCleanupSpawnedObjects(Enemy* e, Scene* s);
static bool cdRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool cdIsVulnerable(const Enemy* e);
static void cdMissilesRightAway(Enemy* e);
static bool isSlash(const Enemy* e);
static void slashInit(Enemy* e, const AttackList* attacks);
static void slashReset(Enemy* e);
static bool slashStartAction(Enemy* e, Scene* s, uint8_t action);
static bool slashStopAction(Enemy* e, Scene* s);
static bool slashOnHopEnd(Enemy* e, Scene* s);
static bool slashRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool slashTargetInAttackRange(Enemy* e);
static bool isKrang(const Enemy* e);
static void krangInit(Enemy* e, const AttackList* attacks);
static void krangReset(Enemy* e, Scene* s);
static bool krangSplitUp(const Enemy* e);
static bool krangIgnoresPattern(Enemy* e, int pattern);
static const char* krangIdleAnim(const Enemy* e);
static bool krangStartAction(Enemy* e, Scene* s, uint8_t action);
static void krangOnHopEnd(Enemy* e, Scene* s);
static bool krangRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void startHop2D(Enemy* e, Scene* s, uint8_t nextAction, float x, float y);
static bool isShredder(const Enemy* e);
static bool isStatue(const Enemy* e);
static void statueInit(Enemy* e, const AttackList* attacks, const AnimSet* fxSet);
static void statueHookEvents(Enemy* e);
static void statueReset(Enemy* e, Scene* s);
static void statueTick(Enemy* e, Scene* s, float dt);
static bool statueRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static bool statueOnAttackEnd(Enemy* e, Scene* s);
static bool statueCanUpdateSummons(const Enemy* e);
static bool statueDeathStaggering(Enemy* e, Scene* s, int step, float dt);
static Vec3 statueProjectileSpawnPosition(Enemy* e);
static void statueFree(Enemy* e);
static void shredderInit(Enemy* e, const AttackList* attacks);
static void shredderReset(Enemy* e, Scene* s);
static void shredderTick(Enemy* e, Scene* s, float dt);
static void shredderCleanupClones(Enemy* e, Scene* s, bool kill);
static void shredderStartAction(Enemy* e, Scene* s, uint8_t action);
static void shredderStartGrudgeReaction(Enemy* e, Scene* s);
static void shredderStartSuperSpecial(Enemy* e, Scene* s);
static void shredderOnHopEnd(Enemy* e, Scene* s);
static bool shredderOnAttackEnd(Enemy* e, Scene* s);
static bool shredderStopAction(Enemy* e, Scene* s);
static bool shredderRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void bossBaseStartAction(Enemy* e, Scene* s, uint8_t action);
static void onStartedGrudgeReaction(Enemy* e);
static bool isSuperShredder(const Enemy* e);
static void superShredderInit(Enemy* e, const AttackList* attacks);
static void superShredderReset(Enemy* e, Scene* s);
static void superShredderTick(Enemy* e, Scene* s, float dt);
static void superShredderFree(Enemy* e);
static bool superShredderRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);
static void superShredderSelectSpecial(Enemy* e, Scene* s);
static void superShredderStartAction(Enemy* e, Scene* s, uint8_t action);
static bool superShredderStopAction(Enemy* e, Scene* s);
static bool superShredderCanStartAttack(const Enemy* e);
static bool superShredderShoot(Enemy* e, Scene* s, const AttackStats* pa, Vec3 dir);
static bool ssInvincible(const Enemy* e);
static bool ssStunActive(const Enemy* e);
static bool isParadoxShredder(const Enemy* e);
static void psStartGrudgeReaction(Enemy* e, Scene* s);
static void psStartProximityReaction(Enemy* e, Scene* s);
static bool psOnAttackEnd(Enemy* e, Scene* s);
static void ssDeactivateShadowLinkClones(Scene* s, bool kill);
static bool tryHandleGrudgeReaction(Enemy* e, Scene* s);
// GetAttackReach (SuperShredder's: his standard attack's with his shadow counter's)
static Rect bossAttackReach(Enemy* e, const AttackStats* a)
{
	Rect r = charGetAttackReach(&e->c, a);
	if (isSuperShredder(e) && a && a == e->boss->standardAttack)
		r = rectUnion(r, e->boss->d->ssShadowCounterReach);
	return r;
}
static void startHop3D(Enemy* e, Scene* s, uint8_t nextAction, Vec3 v);
static struct BossState* B(Enemy* e) { return e->boss; }
static const LvlBoss* BD(const Enemy* e) { return e->boss->d; }

// ParisMath.Clamp (a reversed range collapses onto its first bound)
static float parisClamp(float v, float min, float max)
{
	if (max < min)
		max = min;
	return v < min ? min : v > max ? max : v;
}

static float hpRatio(const Enemy* e) { return e->c.maxHP > 0 ? (float)e->c.hp / (float)e->c.maxHP : 0; }
static bool isEnraged(const Enemy* e) { return hpRatio(e) <= BD(e)->enragedHPRatio; }
static float enragedFactor(const Enemy* e) { return isEnraged(e) ? BD(e)->enragedMovementSpeedFactor : 1.0f; }

// Bebop.SetAnimationSpeed: its blast effect follows.
static void bossSetAnimationSpeed(Enemy* e, float speed)
{
	if (B(e)->hasBlastFX)
		B(e)->blastFX.playSpeed = speed;
	charSetAnimationSpeed(&e->c, speed);
}

// Enemy.UpdateTarget
static void bossUpdateTarget(Enemy* e, Scene* s) { setTarget(e, s, findClosestTarget(e, s)); }

static float animDurationByName(const Enemy* e, const char* name)
{
	if (!name[0])
		return 0;
	int ai = animFind(e->c.anim.set, name);
	if (ai < 0)
		return 0;
	const TanmAnim* an = &e->c.anim.set->anims[ai];
	float t = 0;
	for (int k = 0; k < an->frameCount; k++)
		t += e->c.anim.set->frames[an->firstFrame + k].duration;
	return t;
}

static void attackPositionCenter(const Enemy* e, float* x, float* y)
{
	const LvlBoss* d = BD(e);
	float a = (d->attackPositionTopLeft[0] + d->attackPositionTopRight[0]) / 2.0f;
	float b = (d->attackPositionBottomLeft[0] + d->attackPositionBottomRight[0]) / 2.0f;
	float c = (d->attackPositionTopLeft[1] + d->attackPositionTopRight[1]) / 2.0f;
	*y = (c + (d->attackPositionBottomLeft[1] + d->attackPositionBottomRight[1]) / 2.0f) / 2.0f;
	*x = (a + b) / 2.0f;
}

// ---- Slots (Enemy.IsSlotValid, GetClosestSlot, IsTargetInAttackRange) ----

static bool rectCollidesWithPlayfield(const Scene* s, Rect r, uint16_t mask) { return sceneRectCollidesWithPlayfield(s, r, mask); }

static bool isSlotValid(Enemy* e, Scene* s, const CombatRingSlot* slot)
{
	if (!slot)
		return false;
	if (slot->occupant && slot->occupant != e)
		return false;
	Vec3 p = slotPosition(slot, s, e);
	BodyBox b = e->c.box;
	Rect r = { b.x + (int)p.x, b.y + (int)(p.y - p.z), b.w, b.h };
	bool free = !rectCollidesWithPlayfield(s, r, PLAYFIELD_FLAG_AI);
	Rect layer = { 0, 0, s->map->width * s->map->tileSize, s->map->height * s->map->tileSize };
	bool inLayer = rectContainsRect(layer, r);
	Rect zone = rectInflate(sceneScreenZone(s), 0, 4);
	bool onScreen = rectContainsRect(zone, r);
	if (!onScreen && isBoss(e) && r.y + r.h > zone.y + zone.h)
		onScreen = true;
	return free && inLayer && onScreen;
}

static CombatRingSlot* getClosestSlot(Enemy* e, Scene* s, int types, const CombatRingSlot* exclude)
{
	if (!e->target)
		return NULL;
	CombatRing* r = ring(e->target);
	float best = FLT_MAX;
	CombatRingSlot* result = NULL;
	for (int i = 0; i < 7; i++) {
		CombatRingSlot* slot = &r->slots[i];
		if (!(slot->type & types))
			continue;
		Vec3 p = slotPosition(slot, s, e);
		float d = dist2(p.x, p.y, pos(e).x, pos(e).y);
		if (d < best && slot != exclude && isSlotValid(e, s, slot) && !slotIsBlockedFor(slot, s, e)) {
			best = d;
			result = slot;
		}
	}
	return result;
}

static bool isTargetInAttackRange(Enemy* e, float rx, float ry)
{
	if (isWingnut(e))
		return wingnutTargetInAttackRange(e, rx, ry);
	if (isSlash(e) && e->target) // (Slash.IsTargetInAttackRange: close enough to his target)
		return slashTargetInAttackRange(e);
	if (!e->target)
		return false;
	Vec3 p = pos(e), t = e->target->c.obj.pos;
	float n = dist2(p.x, p.y, rx, ry);
	float dx = fabsf(p.x - t.x), dy = fabsf(p.y - t.y);
	float reach = 8.0f + enemyCurrentAttackReachX(e); // (Player.VulnerabilityReachX)
	if (!(n < 25))
		return dx < reach && dy < 12;
	return true;
}

// ---- LargeRoamer ----

// The roamer's owner: a henchman's is in its boss state, a Knucklehead's its own.
static LargeRoamer* roamerOf(Enemy* e) { return e->boss ? &e->boss->roamer : e->roamer; }
// Owner.UpdateTarget (BossHenchman's, or EnemySpawn's)
static void roamerOwnerUpdateTarget(Enemy* e, Scene* s)
{
	if (e->boss)
		bossUpdateTarget(e, s);
	else
		updateTarget(e, s);
}

static void roamerSetup(Enemy* e)
{
	LargeRoamer* r = roamerOf(e);
	const LvlBoss* d = BD(e);
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	if (d->shIsClone) // (a Shredder clone's attack positions are its creator's only once spawned, after its Init)
		cx = cy = 0;
	r->retargetPlayerDelay = d->roamRetargetPlayerDelay;
	r->retargetSlotDelay = d->roamRetargetSlotDelay;
	r->retargetPositionDelay = d->roamRetargetPositionDelay;
	r->pacingArea = rectOffset(d->roamPacingArea, (int)cx, (int)cy);
	r->facePlayer = d->shouldFacePlayerWhileRoaming;
}

static void roamerReset(LargeRoamer* r)
{
	r->retargetPlayerTimer = 0;
	r->retargetPositionTimer = 0;
	r->timer = 0;
	r->attackReady = false;
}

static bool roamerIsStandstillActive(const LargeRoamer* r) { return r->standstillActiveTimer >= 0; }

static bool roamerUpdateTargetPlayer(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = roamerOf(e);
	if (r->attackReady || e->c.turningAround)
		return true;
	Player* before = e->target;
	r->retargetPlayerTimer -= dt;
	if (r->retargetPlayerTimer <= 0) {
		roamerOwnerUpdateTarget(e, s);
		if (e->target != before && e->target) {
			r->retargetPlayerTimer = r->retargetPlayerDelay;
			enemyReleaseCurrentSlot(e, s);
		} else if (!e->target) {
			if (e->slot)
				enemyReleaseCurrentSlot(e, s);
			r->retargetPlayerTimer = sceneRandomFloat(s, "LargeRoamer.UpdateRoamingTargetPlayer", r->retargetPlayerDelay,
			                                          r->retargetPlayerDelay * 2.0f);
			Rect a = r->pacingArea;
			float x = (float)sceneRandomInt(s, "LargeRoamer.UpdateRoamingTargetPlayer", a.x, a.x + a.w);
			float y = (float)sceneRandomInt(s, "LargeRoamer.UpdateRoamingTargetPlayer", a.y, a.y + a.h);
			if (dist2(pos(e).x, pos(e).y, x, y) > 25)
				setSeekDestination(e, true, x, y);
			r->timer = 0;
			return false;
		}
	}
	return true;
}

static void roamerChangeSlot(Enemy* e, Scene* s)
{
	LargeRoamer* r = roamerOf(e);
	CombatRingSlot* exclude = roamerIsStandstillActive(r) ? r->standstillSlot : NULL;
	CombatRingSlot* slot = getClosestSlot(e, s, r->slotsToAcquire, exclude);
	if (!slot)
		enemyReleaseCurrentSlot(e, s);
	else
		enemyAcquireSlot(e, s, slot);
	if (slot && slot->occupant == e)
		r->previousValidSlot = slot;
}

static bool roamerShouldChangeSlot(Enemy* e, Scene* s)
{
	LargeRoamer* r = roamerOf(e);
	if (!e->slot)
		return true;
	if (slotIsBlockedFor(e->slot, s, e))
		return true;
	if (r->attackReady) {
		if (charIsDead(&e->target->c) || e->target->c.cvt->isInStateKO(&e->target->c))
			return true;
	} else if (r->retargetSlotTimer <= 0) {
		return true;
	}
	return false;
}

static void roamerUpdateTargetSlot(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = roamerOf(e);
	if (!e->target)
		return;
	r->retargetSlotTimer -= dt;
	if (roamerShouldChangeSlot(e, s)) {
		r->retargetSlotTimer = r->retargetSlotDelay;
		roamerChangeSlot(e, s);
		r->attackReady = false;
	}
}

static void roamerUpdateTargetPosition(Enemy* e, Scene* s, float dt)
{
	LargeRoamer* r = roamerOf(e);
	if (!e->target || !e->slot)
		return;
	r->retargetPositionTimer -= dt;
	if (!(r->retargetPositionTimer <= 0))
		return;
	r->retargetPositionTimer = r->retargetPositionDelay;
	if (slotIsBlockedFor(e->slot, s, e))
		roamerChangeSlot(e, s);
	if (!e->slot) {
		setSeekDestination(e, false, 0, 0);
		return;
	}
	Vec3 v = slotPosition(e->slot, s, e);
	if (dist2(pos(e).x, pos(e).y, v.x, v.y) > 25)
		setSeekDestination(e, true, v.x, v.y);
}

static void roamerUpdateStandstill(Enemy* e, float dt)
{
	LargeRoamer* r = roamerOf(e);
	if (roamerIsStandstillActive(r)) {
		r->standstillActiveTimer -= dt;
	} else if (dist2(r->standstillPos[0], r->standstillPos[1], pos(e).x, pos(e).y) <= 4.0f * 4.0f) {
		r->standstillDetectionTimer += dt;
		if (r->standstillDetectionTimer >= 0.25f && e->target) {
			r->standstillActiveTimer = 3.0f;
			r->standstillSlot = r->previousValidSlot;
			r->retargetPlayerTimer = 0;
			r->retargetSlotTimer = 0;
			r->retargetPositionTimer = 0;
		}
	} else {
		r->standstillDetectionTimer = 0;
	}
	if (!roamerIsStandstillActive(r)) {
		r->standstillPositionRefreshTimer += dt;
		if (r->standstillPositionRefreshTimer >= 0.5f) {
			r->standstillPos[0] = pos(e).x;
			r->standstillPos[1] = pos(e).y;
			r->standstillPositionRefreshTimer = 0;
		}
	}
}

static void roamerStartRoaming(Enemy* e, Scene* s)
{
	LargeRoamer* r = roamerOf(e);
	roamerOwnerUpdateTarget(e, s);
	play(e, getIdleAnim(&e->c));
	if (e->hasSeekDestination)
		return;
	if (!e->target) {
		r->retargetPlayerTimer = 0;
		roamerUpdateTargetPlayer(e, s, 0);
	} else if (r->facePlayer) {
		charTurnToFace(&e->c, &e->target->c.obj);
	}
	if (!e->slot)
		r->retargetSlotTimer = 0;
	roamerUpdateTargetSlot(e, s, 0);
	if (!e->hasSeekDestination) {
		r->retargetPositionTimer = 0;
		roamerUpdateTargetPosition(e, s, 0);
	}
}

static void roamerUpdateRoaming(Enemy* e, Scene* s, float dt, float speed, float accel)
{
	LargeRoamer* r = roamerOf(e);
	Character* c = C(e);
	roamerUpdateTargetPlayer(e, s, dt);
	roamerUpdateTargetSlot(e, s, dt);
	roamerUpdateTargetPosition(e, s, dt);
	roamerUpdateStandstill(e, dt);
	Vec3 pc = c->col.correction, cc = c->col.camera;
	if (e->hasSeekDestination && (pc.x != 0 || pc.y != 0 || cc.x != 0 || cc.y != 0)) {
		Player* t = e->target;
		if (t) {
			Vec3 tp = t->c.obj.pos;
			float vx = e->seekDestination[0], vy = e->seekDestination[1];
			if (pc.x != 0)
				vx = pc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x);
			else if (cc.x != 0)
				vx = cc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x);
			if (pc.y != 0)
				vy = pc.y > 0 ? fmaxf(vy, tp.y) : fminf(vy, tp.y);
			else if (cc.y != 0)
				vx = cc.x > 0 ? fmaxf(vx, tp.x) : fminf(vx, tp.x); // (the game's: X again)
			if ((vx != e->seekDestination[0] || vy != e->seekDestination[1]) && dist2(pos(e).x, pos(e).y, vx, vy) > 25)
				setSeekDestination(e, true, vx, vy);
		} else {
			r->retargetPlayerTimer = 0;
		}
	}
	if (c->turningAround)
		return;
	if (e->hasSeekDestination) {
		float dx = e->seekDestination[0] - pos(e).x, dy = e->seekDestination[1] - pos(e).y;
		normalize(&dx, &dy); // (NormalizedOrZero)
		walkInDirection(e, dx, dy, speed, accel, !r->facePlayer && !c->cls->turnAnim[0]);
		if (hasReachedSeekDestination(e))
			setSeekDestination(e, false, 0, 0);
		return;
	}
	if (!animIs(e, getIdleAnim(c))) {
		play(e, getIdleAnim(c));
		c->speed = (Vec3){ 0, 0, 0 };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
	}
}

// ---- Boss ----

// A summon's fields (LvlBoss repeats hpRatio, cooldown (2 floats), once and group: five words each).
static float summonHPRatio(const LvlBoss* d, int i) { return (&d->summonHPRatio0)[i * 5]; }
static Range summonCooldown(const LvlBoss* d, int i) { return (Range){ (&d->summonHPRatio0)[i * 5 + 1], (&d->summonHPRatio0)[i * 5 + 2] }; }
static bool summonOnce(const LvlBoss* d, int i) { return ((const int32_t*)&d->summonHPRatio0)[i * 5 + 3] != 0; }
static int summonGroup(const LvlBoss* d, int i) { return ((const int32_t*)&d->summonHPRatio0)[i * 5 + 4]; }

static float findClosestSummonHPRatio(Enemy* e)
{
	const LvlBoss* d = BD(e);
	float r = hpRatio(e), best = 1;
	for (int i = 0; i < d->summonCount; i++) {
		float h = summonHPRatio(d, i);
		if (r <= h && h <= best)
			best = h;
	}
	return best;
}

static void shuffleInts(Scene* s, const char* site, int* list, int count)
{
	for (int n = count - 1; n > 0; n--) {
		int k = sceneRandomInt(s, site, 0, n);
		int v = list[k];
		list[k] = list[n];
		list[n] = v;
	}
}

static const LevelGroups* gBossGroups;

void enemySetBossGroups(const LevelGroups* groups) { gBossGroups = groups; }

static int poolFor(const Scene* s, int levelIndex)
{
	for (int k = 0; k < s->poolCount; k++)
		if (s->pools[k].sceneObject == levelIndex)
			return k;
	return -1;
}

// Boss.TrySpawnSummon
static bool trySpawnSummon(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	int gi = summonGroup(d, b->summonOptions[b->summonIndex]);
	if (!gBossGroups || gi < 0 || gi >= gBossGroups->groupCount || b->activeSummonCount >= d->summonMaxCount)
		return false;
	const LvlGroup* g = &gBossGroups->groups[gi];
	int valid = 0;
	for (int i = 0; i < g->memberCount; i++)
		if (sceneLevelObject(s, gBossGroups->members[g->firstMember + i]))
			valid++;
	if (b->activeSummonCount + valid <= d->summonMaxCount) {
		// GameObjectPoolManager.SpawnInstancedGroup: a pooled copy of each member, where it was placed.
		for (int i = 0; i < g->memberCount; i++) {
			int idx = gBossGroups->members[g->firstMember + i];
			SceneObject* src = sceneLevelObject(s, idx);
			if (!src)
				continue;
			SceneObject* o = sceneSpawnPooled(s, poolFor(s, idx), src->initialPos);
			if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
				b->activeSummons[b->activeSummonCount++] = o;
		}
		return true;
	}
	int members[32], n = 0;
	for (int i = 0; i < g->memberCount && n < 32; i++)
		if (sceneLevelObject(s, gBossGroups->members[g->firstMember + i]))
			members[n++] = gBossGroups->members[g->firstMember + i];
	shuffleInts(s, "Helpers.Shuffle", members, n);
	int room = d->summonMaxCount - b->activeSummonCount;
	for (int i = 0; i < room && i < n; i++) {
		SceneObject* src = sceneLevelObject(s, members[i]);
		SceneObject* o = sceneSpawnPooled(s, poolFor(s, members[i]), src->initialPos);
		if (o && b->activeSummonCount < BOSS_MAX_SUMMONS)
			b->activeSummons[b->activeSummonCount++] = o;
	}
	return true;
}

// Boss.UpdateSummons
static void updateSummons(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	for (int i = b->activeSummonCount - 1; i >= 0; i--)
		if (!b->activeSummons[i]->active) {
			memmove(&b->activeSummons[i], &b->activeSummons[i + 1], (size_t)(b->activeSummonCount - i - 1) * sizeof(SceneObject*));
			b->activeSummonCount--;
		}
	float before = b->summonHPRatio;
	b->summonHPRatio = findClosestSummonHPRatio(e);
	if (b->summonHPRatio != before) {
		b->summonOptionCount = 0;
		for (int i = 0; i < d->summonCount; i++)
			if (summonHPRatio(d, i) == b->summonHPRatio)
				b->summonOptions[b->summonOptionCount++] = i;
		b->summonOnceCompleted = false;
		if (b->summonOptionCount > 0) {
			shuffleInts(s, "Helpers.Shuffle", b->summonOptions, b->summonOptionCount);
			b->summonIndex = 0;
		}
	}
	if (b->summonOptionCount <= 0)
		return;
	b->summonCooldownTimer -= dt;
	if (!(b->summonCooldownTimer <= 0) || b->summonOnceCompleted)
		return;
	int option = b->summonOptions[b->summonIndex];
	if (!trySpawnSummon(e, s))
		return;
	if (summonOnce(d, option)) {
		b->summonOnceCompleted = true;
		b->summonCooldownTimer = sceneRandomFloat(s, "Boss.UpdateSummons", d->initialSummonCooldown.min,
		                                          d->initialSummonCooldown.max);
		return;
	}
	Range cd = summonCooldown(d, option);
	b->summonCooldownTimer = sceneRandomFloat(s, "Boss.UpdateSummons", cd.min, cd.max);
	if (++b->summonIndex >= b->summonOptionCount) {
		shuffleInts(s, "Helpers.Shuffle", b->summonOptions, b->summonOptionCount);
		b->summonIndex = 0;
	}
}

// Boss.CleanupSpawnedObjects
static void cleanupSpawnedObjects(Enemy* e, Scene* s, bool kill)
{
	struct BossState* b = B(e);
	if (isRatKing(e)) // (RatKing.CleanupSpawnedObjects, before Boss's)
		ratKingCleanupSpawnedObjects(e, s, kill);
	if (isMetalhead(e)) // (Metalhead.CleanupSpawnedObjects, before Boss's)
		metalheadCleanupSpawnedObjects(e, s, kill);
	for (int i = b->activeSummonCount - 1; i >= 0; i--) {
		SceneObject* o = b->activeSummons[i];
		if (!o->active)
			continue;
		if (kill && o->kind == OBJ_ENEMY && o->visibleOnScreen) {
			Enemy* se = (Enemy*)o;
			if (!isKO(se) && !isInStateKO(&se->c))
				changeState(se, s, koStateOf(se)); // Enemy.Kill
		} else if (o->kind == OBJ_ENEMY) {
			despawn((Enemy*)o, s);
		}
	}
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (o->kind == OBJ_PROJECTILE && o->active && ((Projectile*)o)->owner == &e->c.obj)
			projectileKillOrDespawn((Projectile*)o, s, kill && o->visibleOnScreen); // (Kill / Despawn)
	}
	b->activeSummonCount = 0;
	if (isZorax(e)) // (Zorax.CleanupSpawnedObjects, after Boss's)
		zoraxCleanupSpawnedObjects(e, s);
	if (isChromeDome(e)) // (ChromeDome.CleanupSpawnedObjects, after Boss's)
		cdCleanupSpawnedObjects(e, s);
	if (isShredder(e)) // (Shredder.CleanupSpawnedObjects, after Boss's)
		shredderCleanupClones(e, s, kill);
	if (isSuperShredder(e)) // (SuperShredder.CleanupSpawnedObjects: his turrets too)
		ssDeactivateShadowLinkClones(s, kill);
}

static bool canUpdateSummons(const Enemy* e)
{
	if (isStatue(e) && !statueCanUpdateSummons(e)) // (StatueOfTyranny.CanUpdateSummons: asleep only)
		return false;
	return e->c.state != BOSS_INTRO && e->c.state != BOSS_OUTRO && !charIsDead(&e->c);
}

// Boss.AllowOutroInSurvival (ParadoxShredder's: true)
static bool allowOutroInSurvival(const Enemy* e)
{
	return isParadoxShredder(e); // (ParadoxShredder's)
}

// Boss.PostDeathWaitDuration (survival: its own setting)
static float postDeathWaitDuration(const Enemy* e)
{
	return gSurvival ? gSurvival->data->bossPostDeathWaitDuration : BD(e)->bossPostDeathWaitDuration;
}

static bool isBossDeathCompleted(const Enemy* e)
{
	if (isStatue(e)) // (StatueOfTyranny.IsBossDeathCompleted: as soon as it's post-waiting)
		return e->boss->deathState == BOSS_DEATH_POST_WAIT;
	if (e->boss->deathState != BOSS_DEATH_POST_WAIT)
		return false;
	if (e->boss->deathWaitTimer >= postDeathWaitDuration(e))
		return true;
	return gSurvival && allowOutroInSurvival(e); // (survival: only one with an outro is done before the wait)
}

static bool allBossesKO(const Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && ((const Enemy*)o)->boss && o->active && isBossDeathCounted((const Enemy*)o) &&
		    !charIsDead(&((const Enemy*)o)->c))
			return false;
	}
	return true;
}

// Boss.GetAverageBossHPRatio: the counted bosses' still standing (0 if none). (IsBossDeathCounted: every boss's
// outside survival.)
static float averageBossHPRatio(const Scene* s)
{
	float sum = 0;
	int n = 0;
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		const Enemy* e = (const Enemy*)o;
		if (o->kind == OBJ_ENEMY && e->boss && o->active && isBossDeathCounted(e) && !charIsDead(&e->c)) {
			sum += e->c.maxHP == 0 ? 0 : (float)e->c.hp / (float)e->c.maxHP;
			n++;
		}
	}
	return n == 0 ? 0 : sum / (float)n;
}

static bool allBossesDeathCompleted(const Scene* s)
{
	for (int i = 0; i < s->objectCount; i++) {
		const SceneObject* o = s->objects[i];
		if (o->kind == OBJ_ENEMY && ((const Enemy*)o)->boss && o->active && isBossDeathCounted((const Enemy*)o) &&
		    !isBossDeathCompleted((const Enemy*)o))
			return false;
	}
	return true;
}

// Boss.ComputeBossMaxHP: MaxHPGainPerAdditionalPlayer more per extra player, and once more on hard (every boss
// is rank 0, so the rank 2 and 3 gains never apply)
static void computeBossMaxHP(Enemy* e, Scene* s)
{
	int num = s->difficulty == 2 ? 1 : 0;
	e->c.maxHP += (sceneSessionPlayers(s) - 1 + num) * BD(e)->maxHPGainPerAdditionalPlayer; // (PlayerManager's players)
	e->c.hp = e->c.maxHP;
}

// Boss.StopIntro: the cutscene's stand-in goes away and the boss comes alive.
static void stopIntro(Enemy* e, Scene* s)
{
	SceneObject* o = sceneFindByName(s, BD(e)->introCutsceneObjectName);
	if (o && o->kind == OBJ_BASICANIM)
		sceneSetActive(s, o, false);
	animatorResume(&e->c.anim); // (Animator.Resume: the Animator alone)
	computeBossMaxHP(e, s); // (the boss bar's message is the HUD's)
	B(e)->hudStarted = true; // (HasBossBar: message 80, Started, for the HUD)
	sceneBroadcast(s, &e->c.obj, MSG_BOSS_STARTED, &e->c.obj);
}

bool enemyBossHUDStarted(const Enemy* e) { return e->boss && e->boss->hudStarted; }
bool enemyBossHUDGaugeHidden(const Enemy* e) { return e->boss && e->boss->hudGaugeHidden; }
void enemyBossHideHUDGauge(Enemy* e)
{
	if (e->boss)
		e->boss->hudGaugeHidden = true;
}
const char* enemyBossHUDName(const Enemy* e) { return e->boss ? e->boss->d->hudName : ""; }

// ---- BossHenchman: patterns and reactions ----

static int grudgeHitCount(const Enemy* e)
{
	return sceneMultiplayerInt(e->c.scene, isEnraged(e) ? BD(e)->grudgeHitCountEnraged : BD(e)->grudgeHitCountNormal);
}

static bool isGrudgeReactionAvailable(const Enemy* e)
{
	const struct BossState* b = e->boss;
	if (b->isTenderizer && !tenderizerReactionsAvailable(e))
		return false;
	if (isRatKing(e) && !ratKingGrudgeReactionAllowed(e))
		return false;
	if (isChromeDome(e)) // (ChromeDome.IsGrudgeReactionAvailable: never)
		return false;
	if (isKrang(e) && krangSplitUp(e)) // (Krang.IsGrudgeReactionAvailable: not while split up)
		return false;
	if (isSuperShredder(e) && e->c.state >= 37 && e->c.state <= 41) // (SuperShredder's: not in his face grab)
		return false;
	if (b->grudgeHitReceivedCount >= grudgeHitCount(e) && b->grudgeTimer > 0)
		return b->reactionCooldownTimer <= 0;
	return false;
}

static bool isProximityReactionAvailable(const Enemy* e)
{
	const struct BossState* b = e->boss;
	if (b->isTenderizer && !tenderizerReactionsAvailable(e))
		return false;
	return b->proximityReactionReady && b->proximityNearbyCount > 0 && b->reactionCooldownTimer <= 0;
}

static float roamMaxDuration(const Enemy* e) { return isEnraged(e) ? BD(e)->roamMaxDurationEnraged : BD(e)->roamMaxDurationNormal; }

static bool isRoamTimedOut(const Enemy* e)
{
	float m = roamMaxDuration(e);
	return m > 0 && e->boss->roamer.timer >= m;
}

static int specialAttackRepeatCount(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->specialAttackRepeatCountEnraged : BD(e)->specialAttackRepeatCountNormal;
}

static bool isGrudgeAgainstMultiplePlayers(const Enemy* e, const Scene* s)
{
	return sceneSessionPlayers(s) >= BD(e)->grudgeReactionSuperSpecialMinPlayers; // (PlayerManager's players)
}

static void changePattern(Enemy* e, int pattern)
{
	struct BossState* b = B(e);
	if (isChromeDome(e) && cdChangePattern(e, pattern))
		return;
	if (isKrang(e) && krangIgnoresPattern(e, pattern))
		return;
	bool changed = b->currentPattern != pattern;
	b->currentPattern = pattern;
	switch (pattern) {
	case PATTERN_ROAM:
		b->reactionCooldownTimer = 0;
		b->roamer.timer = 0; // LargeRoamer.PreStart
		b->roamer.attackReady = false;
		b->teamUpPreparing = false;
		break;
	case PATTERN_SPECIAL_ATTACK:
		if (changed)
			b->specialAttackRepeatCounter = 0;
		b->specialCurrent = 0;
		break;
	}
}

static void startAction(Enemy* e, Scene* s, uint8_t action);
static void startSuperSpecial(Enemy* e, Scene* s);

// Bebop.IsChargeReady and Rocksteady's: not while its partner is busy for a while yet
static bool isChargeReady(const Enemy* e)
{
	Enemy* partner = e->boss->partner;
	return !(isBebopPair(e) && partner && !charIsDead(&partner->c) &&
	         currentActionTimeEstimate(partner) >= BD(e)->teamUpWaitForPartnerDuration);
}

// BossHenchman.HopDestination: where it's hopping to (NULL when it isn't)
static const Vec3* hopDestination(const Enemy* e)
{
	return e->c.state == HENCH_HOP && !e->boss->hopFinished ? &e->boss->hop.end : NULL;
}

// Bebop's and Rocksteady's partner (or the last one's position): where it hops to, or where it is
static Vec3 partnerPosition(const Enemy* partner)
{
	const Vec3* v = hopDestination(partner);
	return v ? *v : partner->c.obj.pos;
}

// Rocksteady.SelectSpecial: the blast, or the charge (the grenade rain when the charge is off)
static void rocksteadySelectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	double r = sceneRandomDouble(s, "Rocksteady.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	uint8_t other = d->disableCharge ? ACTION_GRENADE_RAIN : ACTION_CHARGE;
	b->specialCurrent = r < (double)k ? ACTION_BLAST : other;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates)
		b->specialCurrent = b->specialCurrent == other ? ACTION_BLAST : other;
	if (b->specialCurrent == ACTION_CHARGE && !isChargeReady(e))
		b->specialCurrent = ACTION_GRENADE_RAIN;
}

// Bebop.SelectSpecial
static void selectSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	if (b->isRocksteady) {
		rocksteadySelectSpecial(e, s);
		return;
	}
	if (b->isTenderizer) {
		tenderizerSelectSpecial(e, s);
		return;
	}
	if (isDuo(e)) {
		duoSelectSpecial(e, s);
		return;
	}
	if (isRatKing(e)) {
		ratKingSelectSpecial(e, s);
		return;
	}
	if (isWingnut(e)) {
		wingnutSelectSpecial(e, s);
		return;
	}
	if (isZorax(e)) {
		zoraxSelectSpecial(e);
		return;
	}
	if (isBaxter(e)) {
		baxterSelectSpecial(e);
		return;
	}
	if (isShredder(e)) // (Shredder.SelectSpecial: none)
		return;
	if (isSuperShredder(e)) {
		superShredderSelectSpecial(e, s);
		return;
	}
	if (isKrang(e)) { // (Krang.SelectSpecial: his rocket punch, in the special pattern)
		if (b->currentPattern == PATTERN_SPECIAL_ATTACK)
			b->specialCurrent = 5;
		return;
	}
	if (isSlash(e)) { // (Slash.SelectSpecial: his shell defense in a grudge, otherwise his tornado grab)
		b->specialCurrent = b->grudgeReactionActive ? 4 : 5;
		return;
	}
	if (isChromeDome(e)) { // (ChromeDome.SelectSpecial: the missiles)
		b->specialCurrent = 5;
		return;
	}
	if (isTraag(e)) { // (GeneralTraag.SelectSpecial: the bazooka)
		b->specialCurrent = 4;
		return;
	}
	if (isMetalhead(e)) { // (Metalhead.SelectSpecial: its extended punch)
		b->specialCurrent = 4;
		return;
	}
	if (isTempestraBoss(e)) { // (Tokka's and Rahzar's: back to roaming; Tempestra's: none)
		if (!isTempestra(e)) {
			changeState(e, s, HENCH_ROAMING);
			b->currentPattern = PATTERN_ROAM;
		}
		return;
	}
	double r = sceneRandomDouble(s, "Bebop.SelectSpecial");
	int total = d->specialBlastRandomWeight + d->specialChargeRandomWeight;
	float k = (float)d->specialBlastRandomWeight / (float)(total > 1 ? total : 1);
	b->specialCurrent = r < (double)k ? ACTION_BLAST : ACTION_CHARGE;
	if (b->specialRandomPrevious == b->specialCurrent && b->specialRandomDuplicateCounter >= d->specialMaxRandomDuplicates)
		b->specialCurrent = b->specialCurrent == ACTION_CHARGE ? ACTION_BLAST : ACTION_CHARGE;
	if (b->specialCurrent == ACTION_CHARGE && !isChargeReady(e))
		b->specialCurrent = ACTION_BLAST;
}

static void startSpecial(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isKrang(e) && b->currentPattern != PATTERN_SPECIAL_ATTACK) // (Krang.StartSpecial: only in the special pattern)
		return;
	if (b->specialCurrent != 0) {
		startAction(e, s, b->specialCurrent);
		b->specialAttackRepeatCounter++;
	} else {
		changePattern(e, PATTERN_ROAM);
	}
	if (isChromeDome(e))
		cdAfterStartSpecial(e);
}

static void startProximityReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isTempestra(e)) // (Tempestra's: none)
		return;
	if (isParadoxShredder(e)) {
		psStartProximityReaction(e, s);
		return;
	}
	b->reactionCooldownTimer = BD(e)->reactionCooldown;
	int k = sceneRandomInt(s, "BossHenchman.StartProximityReaction", 0, b->proximityNearbyCount - 1);
	setTarget(e, s, b->proximityNearby[k]);
	startAction(e, s, ACTION_STANDARD_ATTACK);
}

static void onStartedGrudgeReaction(Enemy* e)
{
	struct BossState* b = B(e);
	b->grudgeReactionActive = true;
	b->reactionCooldownTimer = BD(e)->reactionCooldown;
	b->grudgeHitReceivedCount = 0;
	b->grudgeTimer = 0;
}

static void startGrudgeReaction(Enemy* e, Scene* s)
{
	if (isParadoxShredder(e)) {
		psStartGrudgeReaction(e, s);
		return;
	}
	if (isDuo(e)) {
		duoStartGrudgeReaction(e, s);
		return;
	}
	if (isRatKing(e)) {
		ratKingStartGrudgeReaction(e, s);
		return;
	}
	if (isTempestra(e)) { // (Tempestra's: her zap)
		changeState(e, s, 28);
		return;
	}
	if (isShredder(e)) {
		shredderStartGrudgeReaction(e, s);
		return;
	}
	onStartedGrudgeReaction(e);
	if (isSlash(e)) { // (Slash.StartGrudgeReaction: his shell defense)
		startAction(e, s, 4);
		return;
	}
	if (isChromeDome(e)) { // (ChromeDome.StartGrudgeReaction: his hand fire)
		startAction(e, s, ACTION_STANDARD_ATTACK);
		return;
	}
	if (isGrudgeAgainstMultiplePlayers(e, s) && BD(e)->canDoSuperSpecialAttackAsGrudgeReaction)
		startSuperSpecial(e, s);
	else
		startAction(e, s, ACTION_STANDARD_ATTACK);
}

static void startHop2D(Enemy* e, Scene* s, uint8_t nextAction, float x, float y);
static void chargeAttackPosition(Enemy* e, bool preventCornering, float* outX, float* outY);

static void startPostGrudgeReaction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isShredder(e)) // (Shredder.StartPostGrudgeReaction: none)
		return;
	if (isWingnut(e)) { // Wingnut.StartPostGrudgeReaction: a special, right away
		changePattern(e, PATTERN_SPECIAL_ATTACK);
		selectSpecial(e, s);
		startSpecial(e, s);
		return;
	}
	if (isRahzar(e)) { // Rahzar.StartPostGrudgeReaction: a hop to the side, into its burp
		float x, y;
		chargeAttackPosition(e, true, &x, &y);
		startHop2D(e, s, 4, x, y);
		return;
	}
	if (isGrudgeAgainstMultiplePlayers(e, s) && BD(e)->canDoSuperSpecialAttackAsPostGrudgeReaction) {
		startSuperSpecial(e, s);
	} else if (b->currentPattern != PATTERN_SUPER_SPECIAL_ATTACK || BD(e)->canPostGrudgeSpecialOverrideSuperSpecial) {
		changePattern(e, PATTERN_SPECIAL_ATTACK);
		selectSpecial(e, s);
		startSpecial(e, s);
	}
}

// Bebop.StartSuperSpecial (Rocksteady's: the grenade rain)
static void startSuperSpecial(Enemy* e, Scene* s)
{
	if (isTempestraBoss(e)) { // (Tempestra's: her zap; Tokka's and Rahzar's: BossHenchman's, none)
		if (isTempestra(e))
			changeState(e, s, 28);
	} else if (isDuo(e) || isRatKing(e)) { // (Dirtbag's, Groundchuck's and the Rat King's: none, back to roaming)
		changePattern(e, PATTERN_ROAM);
		changeState(e, s, ENEMY_IDLE);
	} else if (isTenderizer(e)) { // (Tenderizer's: the roll-over)
		startAction(e, s, 7);
	} else if (isWingnut(e)) { // (Wingnut's: the missiles)
		startAction(e, s, 5); // (WINGNUT_ACTION_MISSILE)
	} else if (isMetalhead(e)) { // (Metalhead's: the missile rain)
		startAction(e, s, 5);
	} else if (isZorax(e)) {
		zoraxStartSuperSpecial(e, s);
	} else if (isBaxter(e)) {
		baxterStartSuperSpecial(e, s);
	} else if (isTraag(e)) { // (GeneralTraag.StartSuperSpecial: the shield)
		startAction(e, s, 5);
	} else if (isChromeDome(e)) { // (ChromeDome.StartSuperSpecial: the first-person attack)
		startAction(e, s, 6);
	} else if (isShredder(e)) {
		shredderStartSuperSpecial(e, s);
	} else if (isSuperShredder(e)) { // (SuperShredder.StartSuperSpecial: his mutagen defect)
		startAction(e, s, 4);
	} else if (isKrang(e)) { // (Krang.StartSuperSpecial: a hop to the arena's center, to split up)
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		startHop2D(e, s, 6, cx, cy);
	} else if (isSlash(e)) { // (Slash.StartSuperSpecial: up off the arena's center, his stalactites)
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		startHop3D(e, s, 6, (Vec3){ cx, cy, 300 });
	}
	else if (isRocksteady(e))
		startAction(e, s, ACTION_GRENADE_RAIN);
	else
		startAction(e, s, BD(e)->disableLaserFrenzy ? ACTION_BLAST : ACTION_LASER_FRENZY);
}

// BossHenchman.TryStartAttack
static bool bossTryStartAttack(Enemy* e)
{
	struct BossState* b = B(e);
	if (isTempestra(e) && b->isInVirtualMode) // (Tempestra, virtual: never)
		return false;
	if (isZorax(e) && zoraxTryStartAttackFirst(e))
		return true;
	if (isSuperShredder(e) && !superShredderCanStartAttack(e)) // (SuperShredder.TryStartAttack: not while stunned)
		return false;
	if (!isReadyToAttack(e))
		return false;
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		if (!b->roamer.attackReady) {
			if (!isRoamTimedOut(e) && !isGrudgeReactionAvailable(e))
				return isProximityReactionAvailable(e);
			return true;
		}
		return false;
	default:
		return true;
	}
}

// Enemy.CanDoBehavior
static bool canDoBehavior(const Enemy* e) { return !charIsDead(&e->c) && !charIsFrozen(&e->c); }

// BossHenchman.SelectAttack
static void bossSelectAttack(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isZorax(e) && zoraxSelectAttack(e, s))
		return;
	if (!canDoBehavior(e))
		return;
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		if (isProximityReactionAvailable(e))
			startProximityReaction(e, s);
		else if (isGrudgeReactionAvailable(e))
			startGrudgeReaction(e, s);
		break;
	case PATTERN_SPECIAL_ATTACK:
		if (b->specialCurrent == 0) {
			selectSpecial(e, s);
			b->specialRandomPrevious = b->specialCurrent; // (then always counted as a duplicate)
			if (b->specialRandomPrevious == b->specialCurrent)
				b->specialRandomDuplicateCounter++;
			else
				b->specialRandomDuplicateCounter = 0;
		}
		startSpecial(e, s);
		break;
	case PATTERN_SUPER_SPECIAL_ATTACK:
		startSuperSpecial(e, s);
		break;
	}
}

static void detectPlayersInProximity(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	b->proximityNearbyCount = 0;
	Rect zone = rectOffset(BD(e)->proximityReactionZone, (int)pos(e).x, (int)pos(e).y);
	for (int i = 0; i < s->playerCount; i++) {
		Player* p = s->players[i];
		const Character* pc = &p->c;
		Rect r = { pc->box.x + (int)pc->obj.pos.x, pc->box.y + (int)pc->obj.pos.y, pc->box.w, pc->box.h };
		if (!charIsDead(pc) && !pc->cvt->isInStateKO(pc) && pc->obj.visibleOnScreen && rectIntersects(r, zone))
			b->proximityNearby[b->proximityNearbyCount++] = p;
	}
}

static void updateProximity(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	detectPlayersInProximity(e, s);
	if (b->proximityNearbyCount > 0) {
		b->proximityActivateTimer += dt;
		b->proximityClearTimer = 0;
		if (b->proximityActivateTimer > BD(e)->proximityReactionActivateDelay)
			b->proximityReactionReady = true;
	} else {
		b->proximityClearTimer += dt;
		if (b->proximityClearTimer >= BD(e)->proximityClearDelay) {
			b->proximityActivateTimer = 0;
			b->proximityReactionReady = false;
		}
	}
}

// ---- Hops ----

static float hopDuration(const Enemy* e, bool far)
{
	float n = BD(e)->hopDuration;
	if (isEnraged(e))
		n /= fmaxf(BD(e)->enragedMovementSpeedFactor, 0.01f);
	if (far)
		n *= FAR_HOP_DURATION_SCALE_FACTOR;
	return n;
}

static float hopIntensity(const Enemy* e, bool far) { return BD(e)->hopIntensity * (far ? FAR_HOP_INTENSITY_SCALE_FACTOR : 1.0f); }

// MathHelper.CatmullRom (FNA)
static float catmullRom(float v1, float v2, float v3, float v4, float amount)
{
	double sq = (double)(amount * amount);
	double cu = sq * (double)amount;
	return (float)(0.5 * (2.0 * (double)v2 + (double)((v3 - v1) * amount) +
	                      (2.0 * (double)v1 - 5.0 * (double)v2 + 4.0 * (double)v3 - (double)v4) * sq +
	                      (3.0 * (double)v2 - (double)v1 - 3.0 * (double)v3 + (double)v4) * cu));
}

static void tweenTick(SplineTween* t, float dt)
{
	t->timer += dt;
	if (t->duration != 0) {
		float k = t->timer / t->duration;
		t->progress = k < 0 ? 0 : k > 1 ? 1 : k;
	} else {
		t->progress = 1;
	}
	t->pos = (Vec3){ catmullRom(t->control.x, t->start.x, t->end.x, t->control.x, t->progress),
	                 catmullRom(t->control.y, t->start.y, t->end.y, t->control.y, t->progress),
	                 catmullRom(t->control.z, t->start.z, t->end.z, t->control.z, t->progress) };
}

static void tweenStart(SplineTween* t, Vec3 start, Vec3 end, Vec3 control, float duration)
{
	t->start = start;
	t->end = end;
	t->control = control;
	t->timer = 0;
	t->duration = duration;
	tweenTick(t, 0);
}

static bool tweenFinished(const SplineTween* t) { return t->progress >= 1; }

// BossHenchman.FindValidHopDestination: down toward the attack area's center until there's floor (keeping the
// first spot's X and Y, as the game does).
static Vec3 findValidHopDestination(Enemy* e, Scene* s, float x, float y)
{
	Vec3 v = { x, y, 0 };
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	float dx = (float)signi(cx - x), dy = (float)signi(cy - y);
	const LvlBoss* d = BD(e);
	for (int n = 50; n > 0; n--) {
		uint16_t flags;
		bool empty;
		int16_t h = physicsFindFloor(s->map, e->c.box, x, y, &flags, &empty);
		if (empty) {
			h = 0;
			flags = PLAYFIELD_FLAG_FLOOR;
		}
		if ((flags & PLAYFIELD_FLAG_FLOOR) && h < 32767) {
			v.z = h;
			return v;
		}
		x += dx * 8.0f;
		y += dy * 8.0f;
		if (y < fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]) &&
		    y > fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]))
			return pos(e);
	}
	return pos(e);
}

static void startHopState(Enemy* e, Scene* s, uint8_t nextAction)
{
	B(e)->hopNextAction = nextAction;
	changeState(e, s, HENCH_HOP);
}

static void startHop2D(Enemy* e, Scene* s, uint8_t nextAction, float x, float y)
{
	struct BossState* b = B(e);
	b->isHop3D = false;
	Vec3 v = findValidHopDestination(e, s, x, y);
	Vec3 p = pos(e);
	float dx = p.x - v.x, dy = p.y - v.y, dz = p.z - v.z;
	bool far = dx * dx + dy * dy + dz * dz >= FAR_HOP_DISTANCE_SQUARED;
	tweenStart(&b->hop, p, v, (Vec3){ v.x, v.y, p.z - hopIntensity(e, far) }, hopDuration(e, far));
	startHopState(e, s, nextAction);
}

// BossHenchman.StartHop(action, Vector3): straight there, up to the height it's at (its arc above the higher end)
static void startHop3D(Enemy* e, Scene* s, uint8_t nextAction, Vec3 v)
{
	struct BossState* b = B(e);
	b->isHop3D = true;
	Vec3 p = pos(e);
	float dx = p.x - v.x, dy = p.y - v.y, dz = p.z - v.z;
	bool far = dx * dx + dy * dy + dz * dz >= FAR_HOP_DISTANCE_SQUARED;
	tweenStart(&b->hop, p, v, (Vec3){ v.x, v.y, fmaxf(p.z, v.z) - hopIntensity(e, far) }, hopDuration(e, far));
	startHopState(e, s, nextAction);
}

static void chargeAttackPosition(Enemy* e, bool preventCornering, float* outX, float* outY);
static void onHopEnd(Enemy* e, Scene* s);

static void startHopToCharge(Enemy* e, Scene* s, bool preventCornering)
{
	float x, y;
	chargeAttackPosition(e, preventCornering, &x, &y);
	if (sqrtf(dist2(x, y, pos(e).x, pos(e).y)) <= 32) {
		B(e)->hopNextAction = ACTION_CHARGE;
		onHopEnd(e, s);
	} else {
		startHop2D(e, s, ACTION_CHARGE, x, y);
	}
}

// Bebop.StartHopToBlast
static void startHopToBlast(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	float x, y;
	chargeAttackPosition(e, false, &x, &y);
	if (sqrtf(dist2(x, y, pos(e).x, pos(e).y)) <= 32) {
		b->blastStartPosition[0] = pos(e).x;
		b->blastStartPosition[1] = pos(e).y;
		b->hopNextAction = isChargeReady(e) ? ACTION_CHARGE : ACTION_STANDARD_ATTACK;
		onHopEnd(e, s);
	} else {
		b->blastStartPosition[0] = x;
		b->blastStartPosition[1] = y;
		startHop2D(e, s, ACTION_BLAST, x, y);
	}
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// Rocksteady.StartHopToBlast: to one of the attack area's corners (the side away from Bebop, when he's there),
// then down (or up) that side.
static void rocksteadyStartHopToBlast(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	b->grudgeHitReceivedCount = 0;
	b->grudgeTimer = 0;
	b->blastIndex = 0;
	int n = sceneRandomInt(s, "Rocksteady.StartHopToBlast", 0, 3);
	// (the side away from Bebop, when he's there)
	if (b->partner && !charIsDead(&b->partner->c)) {
		float vx = partnerPosition(b->partner).x, cx = s->camera->x + CAMERA_FRAME_W / 2.0f;
		if ((n & 1) == 0) {
			if (vx < cx)
				n |= 1;
		} else if (vx > cx) {
			n &= -2;
		}
	}
	const float* start, *end;
	switch (n) {
	case 0:  start = d->attackPositionTopLeft; end = d->attackPositionBottomLeft; break;
	case 1:  start = d->attackPositionTopRight; end = d->attackPositionBottomRight; break;
	case 2:  start = d->attackPositionBottomLeft; end = d->attackPositionTopLeft; break;
	default: start = d->attackPositionBottomRight; end = d->attackPositionTopRight; break;
	}
	b->blastStartCorner[0] = start[0];
	b->blastStartCorner[1] = start[1];
	b->blastEndCorner[0] = end[0];
	b->blastEndCorner[1] = end[1];
	startHop2D(e, s, ACTION_BLAST, start[0], start[1]);
}

// Rocksteady.ContinueHopToBlast: the next spot along that side.
static void continueHopToBlast(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	float t = parisClamp((float)b->blastIndex / (float)(BLAST_STEP_COUNT - 1), 0, 1);
	startHop2D(e, s, ACTION_BLAST, lerpf(b->blastStartCorner[0], b->blastEndCorner[0], t),
	           lerpf(b->blastStartCorner[1], b->blastEndCorner[1], t));
}

// Rocksteady.StartHopToGrenadeRain: somewhere around the attack area's center.
static void startHopToGrenadeRain(Enemy* e, Scene* s)
{
	float cx, cy;
	attackPositionCenter(e, &cx, &cy);
	Rect r = rectOffset(BD(e)->grenadeRainRandomArea, (int)cx, (int)cy);
	int x = sceneRandomInt(s, "Rocksteady.StartHopToGrenadeRain", r.x, r.x + r.w); // (Rectangle.GetRandom)
	int y = sceneRandomInt(s, "Rocksteady.StartHopToGrenadeRain", r.y, r.y + r.h);
	startHop2D(e, s, ACTION_GRENADE_RAIN, (float)x, (float)y);
}

static void stopHop(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (isBaxter(e) && b->hopNextAction == 6) // (Baxter.StopHop: not into his capsule)
		return;
	if (isTraag(e) && traagStopHop(e, s))
		return;
	if (b->hopFinished)
		return;
	scenePlaySound(s, F(e)->landSound);
	c->canBePushedBack = true;
	c->canPushbackBeMirrored = true;
	c->collisionMask |= COL_PLAYFIELD;
	c->displacementEnabled = true;
	c->speed.x = 0;
	c->maxSpeed.x = 0;
	sceneInvalidate(s, &c->obj);
	spawnDustFX(e, s, "Dustjumplanding", "DustjumplandingBigcharacters", -0.1f);
	b->hopFinished = true;
}

// Bebop.OnHopEnd (and Rocksteady's), then BossHenchman's
static void onHopEnd(Enemy* e, Scene* s)
{
	uint8_t next = B(e)->hopNextAction;
	if (isShredder(e)) {
		shredderOnHopEnd(e, s);
		return;
	}
	if (isMetalhead(e) && metalheadOnHopEnd(e, s))
		return;
	if (isTraag(e) && traagOnHopEnd(e, s))
		return;
	if (isSlash(e) && slashOnHopEnd(e, s))
		return;
	if (isKrang(e)) // (Krang.OnHopEnd, then BossHenchman's)
		krangOnHopEnd(e, s);
	if (isBaxter(e) && next == 6) { // (Baxter.OnHopEnd: into his capsule)
		changeState(e, s, 34);
		return;
	}
	if (isZorax(e) && next == 6) // (Zorax.OnHopEnd: its safety reaction, then BossHenchman's)
		zxStartSafetyReaction(e, s);
	// (Dirtbag's, Groundchuck's, the Rat King's and Rahzar's: BossHenchman's alone)
	if (next == ACTION_BLAST && !isDuo(e) && !isRatKing(e) && !isTempestraBoss(e) && !isMetalhead(e) && !isZorax(e))
		changeState(e, s, BEBOP_BLAST);
	else if (next == ACTION_GRENADE_RAIN && isRocksteady(e))
		changeState(e, s, ROCKSTEADY_GRENADE_RAIN);
	if (next == ACTION_CHARGE)
		changeState(e, s, HENCH_CHARGE);
	else if (!e->c.stateChanged)
		changeState(e, s, ENEMY_IDLE);
	if (isRatKing(e))
		ratKingOnHopEnd(e, s);
}

static bool chargeAttackSide(Enemy* e, float left, float right, bool preventCornering)
{
	Enemy* partner = B(e)->partner;
	if (isZorax(e)) // (Zorax.GetChargeAttackSide: the farther side)
		return fabsf(pos(e).x - left) > fabsf(pos(e).x - right);
	if (isBebopPair(e) && partner && !charIsDead(&partner->c)) { // (Bebop's and Rocksteady's: away from the other)
		float vx = partnerPosition(partner).x;
		return fabsf(vx - left) > fabsf(vx - right);
	}
	Vec3 p = pos(e);
	bool flag = fabsf(p.x - left) < fabsf(p.x - right);
	if (preventCornering && e->target && fabsf((flag ? left : right) - e->target->c.obj.pos.x) < 96)
		flag = !flag;
	return flag;
}

static void chargeAttackPosition(Enemy* e, bool preventCornering, float* outX, float* outY)
{
	const LvlBoss* d = BD(e);
	Vec3 p = pos(e);
	float y = parisClamp(e->target ? e->target->c.obj.pos.y : p.y, fminf(d->attackPositionTopLeft[1], d->attackPositionTopRight[1]),
	                     fmaxf(d->attackPositionBottomLeft[1], d->attackPositionBottomRight[1]));
	float kl = parisClamp((y - d->attackPositionTopLeft[1]) / fmaxf(d->attackPositionBottomLeft[1] - d->attackPositionTopLeft[1], 1), 0, 1);
	float kr = parisClamp((y - d->attackPositionTopRight[1]) / fmaxf(d->attackPositionBottomRight[1] - d->attackPositionTopRight[1], 1), 0, 1);
	float l = lerpf(d->attackPositionTopLeft[0], d->attackPositionBottomLeft[0], kl);
	float r = lerpf(d->attackPositionTopRight[0], d->attackPositionBottomRight[0], kr);
	*outX = chargeAttackSide(e, l, r, preventCornering) ? l : r;
	*outY = y;
}

// ---- Actions ----

static void applyInterruptedAttackCooldown(Enemy* e, const Scene* s)
{
	e->attackCooldownTimer = fminf(e->attackCooldownTimer, BD(e)->actionInterruptCooldown[s->difficulty]);
}

// StartAction: Dirtbag's and Groundchuck's own, or the rest's
static void startAction(Enemy* e, Scene* s, uint8_t action)
{
	if (isTempestraBoss(e)) {
		if (isTempestra(e)) // (Tempestra's: none)
			return;
		enemyReleaseCurrentSlot(e, s);
		if (isTokka(e) && action == ACTION_CHARGE) // (Tokka: its spinning shell where it stands)
			changeState(e, s, HENCH_CHARGE);
		else if (isRahzar(e) && action == 4) // (Rahzar: its burp)
			changeState(e, s, 29);
		else
			bossBaseStartAction(e, s, action);
		return;
	}
	if (isWingnut(e) && wingnutStartAction(e, s, action))
		return;
	if (isMetalhead(e) && metalheadStartAction(e, s, action))
		return;
	if (isZorax(e) && zoraxStartAction(e, s, action))
		return;
	if (isBaxter(e) && baxterStartAction(e, s, action))
		return;
	if (isTraag(e) && traagStartAction(e, s, action))
		return;
	if (isChromeDome(e) && cdStartAction(e, s, action))
		return;
	if (isSlash(e) && slashStartAction(e, s, action))
		return;
	if (isKrang(e) && krangStartAction(e, s, action))
		return;
	if (isShredder(e)) {
		shredderStartAction(e, s, action);
		return;
	}
	if (isSuperShredder(e)) {
		superShredderStartAction(e, s, action);
		return;
	}
	if (isDuo(e))
		duoStartAction(e, s, action);
	else if (!ratKingStartAction(e, s, action))
		bossBaseStartAction(e, s, action);
}

// Bebop.StartAction (or Rocksteady's), then BossHenchman's
static void bossBaseStartAction(Enemy* e, Scene* s, uint8_t action)
{
	struct BossState* b = B(e);
	if (b->isTenderizer && tenderizerStartAction(e, s, action))
		return;
	enemyReleaseCurrentSlot(e, s);
	if (b->isRocksteady && action != ACTION_BLAST)
		b->gunDrawn = false;
	if (isBebopPair(e)) {
		const LvlBoss* d = BD(e);
		if (action == ACTION_BEBOP_ROCKSTEADY_CHARGE) { // (its partner's team-up: the charge, at the partner's target)
			if (b->partner && b->partner->target)
				setTarget(e, s, b->partner->target);
			b->chargePreventUpdateTarget = true;
			action = ACTION_CHARGE;
		} else if (action == ACTION_CHARGE && b->partner &&
		           currentActionTimeEstimate(b->partner) < d->teamUpWaitForPartnerDuration) {
			// (both charge: its partner joins in, at the player closest to the camera's center)
			Player* closest = NULL;
			float best = FLT_MAX, cx = s->camera->x + CAMERA_FRAME_W / 2.0f, cy = s->camera->y + CAMERA_FRAME_H / 2.0f;
			for (int i = 0; i < s->playerCount; i++) { // Enemy.FindClosestTarget(CenterPos)
				Player* p = s->players[i];
				if (!charIsDead(&p->c) && !p->c.cvt->isInStateKO(&p->c) && !ringIsFull(ring(p))) {
					float d2 = dist2(p->c.obj.pos.x, p->c.obj.pos.y, cx, cy);
					if (d2 < best) {
						best = d2;
						closest = p;
					}
				}
			}
			setTarget(e, s, closest);
			if (!e->target)
				bossUpdateTarget(e, s);
			startTeamUpRequest(e, HENCH_CHARGE, b->partner, ACTION_BEBOP_ROCKSTEADY_CHARGE, d->teamUpWaitForPartnerDuration,
			                   HENCH_CHARGE);
			return;
		}
	}
	switch (action) {
	case ACTION_LASER_FRENZY: // (Rocksteady's grenade rain)
		if (b->isRocksteady)
			startHopToGrenadeRain(e, s);
		else
			changeState(e, s, BEBOP_LASER_FRENZY);
		return;
	case ACTION_BLAST:
		if (b->isRocksteady)
			rocksteadyStartHopToBlast(e, s);
		else
			startHopToBlast(e, s);
		return;
	case ACTION_STANDARD_ATTACK:
		bossUpdateTarget(e, s);
		if (!b->roamer.attackReady && e->target) {
			enemyAcquireSlot(e, s, getClosestSlot(e, s, SLOT_ATTACK, NULL));
			b->roamer.retargetPositionTimer = 0;
			e->currentAttackReach = bossAttackReach(e, b->standardAttack);
			b->roamer.attackReady = true;
			Vec3 v = e->slot ? slotPosition(e->slot, s, e) : (Vec3){ 0, 0, 0 };
			if (e->target && e->slot && isTargetInAttackRange(e, v.x, v.y))
				changeState(e, s, HENCH_STANDARD_ATTACK);
			else if (isBaxter(e) && b->grudgeTimer == 0) // (DoGrudgeEvenIfNotInRange)
				changeState(e, s, HENCH_STANDARD_ATTACK);
			else if (e->c.state != HENCH_ROAMING)
				changeState(e, s, HENCH_ROAMING);
		} else {
			changeState(e, s, HENCH_STANDARD_ATTACK);
		}
		break;
	case ACTION_CHARGE:
		bossUpdateTarget(e, s);
		startHopToCharge(e, s, b->grudgeReactionActive);
		break;
	case ACTION_TAUNT:
		changeState(e, s, HENCH_TAUNT);
		break;
	}
}

// BossHenchman.RollSuperSpecialAttackRequirementRandom: the requirements to come, each of its range once, shuffled
// (not starting with the one just used, when it can help it)
static void rollSuperSpecialRequirement(Enemy* e, Scene* s, int cannotBeFirst)
{
	struct BossState* b = B(e);
	Range r = BD(e)->superSpecialAttackRequirementRandom;
	if (r.min == 0 && r.max == 0)
		return;
	int n = (int)(r.max - r.min) + 1;
	if (r.min < 1 || n < 2 || n > 16)
		return;
	int k = 8;
	while (--k > 0) {
		for (int i = 0; i < n; i++)
			b->superSpecialRequirements[i] = i + (int)r.min;
		b->superSpecialRequirementCount = n;
		shuffleInts(s, "Helpers.Shuffle", b->superSpecialRequirements, n);
		if (cannotBeFirst < 0 || cannotBeFirst != b->superSpecialRequirements[0])
			break;
	}
}

// BossHenchman.SuperSpecialAttackRequirementCurrent
static int superSpecialRequirementCurrent(const Enemy* e)
{
	const struct BossState* b = e->boss;
	return b->superSpecialRequirementCount > 0 ? b->superSpecialRequirements[0] : BD(e)->superSpecialAttackRequirement;
}

static void stopAction(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	const LvlBoss* d = BD(e);
	if (isZorax(e) && zoraxStopAction(e))
		return;
	if (isSlash(e) && slashStopAction(e, s))
		return;
	if (isShredder(e) && shredderStopAction(e, s))
		return;
	if (isSuperShredder(e) && superShredderStopAction(e, s))
		return;
	if (isBaxter(e))
		baxterStopAction(e);
	if (isChromeDome(e) && b->currentPattern == PATTERN_ROAM) // (ChromeDome.StopAction: missiles right away)
		cdMissilesRightAway(e);
	bool wasSpecial = b->currentPattern == PATTERN_SPECIAL_ATTACK; // (GeneralTraag.StopAction)
	if (!isGrudgeReactionAvailable(e))
		applyNormalAttackCooldown(e, s);
	switch (b->currentPattern) {
	case PATTERN_ROAM:
		b->standardAttackCount++;
		if (b->standardAttackCount >= d->roamAttackCountBeforeSpecial && d->roamAttackCountBeforeSpecial > 0) {
			changePattern(e, PATTERN_SPECIAL_ATTACK);
			b->standardAttackCount = 0;
		} else if (b->standardAttackCount >= d->superSpecialAttackNormalRequirement && d->superSpecialAttackNormalRequirement > 0) {
			changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
			b->standardAttackCount = 0;
		} else {
			changePattern(e, PATTERN_ROAM);
		}
		break;
	case PATTERN_SPECIAL_ATTACK: {
		int repeat = specialAttackRepeatCount(e);
		if (b->specialAttackRepeatCounter < repeat && repeat > 0 && !isGrudgeReactionAvailable(e)) {
			e->attackCooldownTimer = d->specialActionRepeatCooldown[s->difficulty];
			break;
		}
		b->specialCurrent = 0;
		b->specialAttackRepeatCounter = 0;
		b->specialAttacksCompleted++;
		int req = superSpecialRequirementCurrent(e);
		if (b->specialAttacksCompleted >= req && req > 0) {
			if (b->superSpecialRequirementCount > 0) {
				b->superSpecialRequirementCount--;
				memmove(&b->superSpecialRequirements[0], &b->superSpecialRequirements[1],
				        (size_t)b->superSpecialRequirementCount * sizeof(int));
				if (b->superSpecialRequirementCount == 0)
					rollSuperSpecialRequirement(e, s, req);
			}
			b->specialAttacksCompleted = 0;
			changePattern(e, PATTERN_SUPER_SPECIAL_ATTACK);
		} else {
			changePattern(e, PATTERN_ROAM);
		}
		break;
	}
	case PATTERN_SUPER_SPECIAL_ATTACK:
		changePattern(e, PATTERN_ROAM);
		break;
	}
	if (isTraag(e))
		traagAfterStopAction(e, wasSpecial);
}

static bool handleTaunt(Enemy* e, Scene* s)
{
	if (B(e)->tauntReadyTimer > 0) {
		startAction(e, s, ACTION_TAUNT);
		return true;
	}
	return false;
}

// ---- States ----

static void bossStateIntro(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (gSurvival) { // (survival: idle, unhurtable, till the arena)
			play(e, e->c.cls->idleAnim);
			e->c.canBeHurt = false;
		} else {
			charStopAnimation(&e->c);
		}
		break;
	case STEP_TICK:
		if (gSurvival && !survivalIsInArena(gSurvival))
			break;
		changeState(e, s, ENEMY_IDLE); // OnIntroDone (BossHenchman: then back to roaming)
		changePattern(e, PATTERN_ROAM);
		break;
	case STEP_DESTRUCTOR:
		stopIntro(e, s);
		e->c.canBeHurt = true;
		break;
	}
}

// Boss.StateOutro
static void bossStateOutro(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		e->c.canBeHurt = false;
		e->c.canDoDamage = false;
		if (e->koInstigator) // (the player who finished it: the award's)
			e->koInstigator->finalHitOnBoss = true;
		SceneObject* o = sceneFindByName(s, BD(e)->outroCutsceneObjectName);
		if (o)
			sceneSetActive(s, o, true);
		break;
	}
	case STEP_TICK: {
		if (b->sentCompletionScreenRequest)
			break;
		SceneObject* o = sceneFindByName(s, BD(e)->outroCutsceneObjectName);
		bool playing = o && o->kind == OBJ_CUTSCENE && o->active && ((CutscenePlayer*)o)->state != 2;
		if (!playing) {
			b->sentCompletionScreenRequest = true;
			if (gSurvival) { // (survival: it just leaves the wave)
				e->isActiveInWave = false;
			} else {
				// ShowLevelCompletion: the HUD's completion screen, then the post-credit cutscene.
				s->levelCompletionRequested = true;
				s->postCreditCutscene = BD(e)->postCreditCutsceneObjectName;
			}
		}
		break;
	}
	}
}

// BossHenchman.StateIdle around Boss's, around Enemy's
static void bossStateIdle(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_TICK: {
		const char* idle = getIdleAnim(c);
		if (!c->turningAround && (!animIs(e, idle) || (isEnraged(e) && c->anim.playSpeed != BD(e)->enragedMovementSpeedFactor)))
			charPlayAnimation(c, idle, false, enragedFactor(e));
		if (b->currentPattern == PATTERN_ROAM) {
			changeState(e, s, HENCH_ROAMING);
			return;
		}
		if (handleTaunt(e, s) || updateTeamUp(e, s, dt))
			return;
		break;
	}
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		break;
	}
	baseStateIdle(e, s, step, dt);
	// Boss.StateIdle
	if (step == STEP_TICK) {
		if (!c->turningAround)
			bossUpdateTarget(e, s);
		if (!isWingnut(e) && !isZorax(e)) // (ShouldFaceTargetOnIdle: not Wingnut, Zorax)
			charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		if (bossTryStartAttack(e))
			bossSelectAttack(e, s);
	}
}

static void henchStateRoaming(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		roamerStartRoaming(e, s);
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK: {
		if (isRoamTimedOut(e) && b->currentPattern == PATTERN_ROAM)
			changePattern(e, PATTERN_SPECIAL_ATTACK);
		if (isGrudgeReactionAvailable(e)) {
			startGrudgeReaction(e, s);
			break;
		}
		if (handleTaunt(e, s) || updateTeamUp(e, s, dt))
			break;
		if (bossTryStartAttack(e)) {
			bossSelectAttack(e, s);
			break;
		}
		if (b->roamer.attackReady && e->target && e->slot) {
			Vec3 v = slotPosition(e->slot, s, e);
			if (isTargetInAttackRange(e, v.x, v.y)) {
				setSeekDestination(e, false, 0, 0);
				changeState(e, s, HENCH_STANDARD_ATTACK);
				break;
			}
		}
		float f = enragedFactor(e);
		roamerUpdateRoaming(e, s, dt, c->cls->walkSpeed * f * enemyMoveFactor(e), c->cls->walkAcceleration * f * enemyMoveFactor(e));
		if (e->hasSeekDestination) {
			if (isEnraged(e))
				bossSetAnimationSpeed(e, c->anim.playSpeed * BD(e)->enragedMovementSpeedFactor);
			if (e->target) {
				float n = dist2(pos(e).x, pos(e).y, e->target->c.obj.pos.x, e->target->c.obj.pos.y);
				if (F(e)->alwaysFaceTargetDist < 0 || n < e->alwaysFaceTargetDistSqr) { // (TryTurnToFace)
					if (isZorax(e))
						zoraxTryTurnToFace(e, s);
					else
						charTurnToFace(c, &e->target->c.obj);
				}
			}
		} else {
			bossSetAnimationSpeed(e, f);
		}
		break;
	}
	case STEP_DESTRUCTOR:
		stopWalk(e);
		break;
	}
}

static void henchStateTaunt(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		c->speed = (Vec3){ 0, 0, charGravityMax(c) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		play(e, BD(e)->tauntAnim);
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (c->anim.finished)
			changeState(e, s, ENEMY_IDLE);
		else if (isGrudgeReactionAvailable(e))
			startGrudgeReaction(e, s);
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		b->tauntCooldownTimer = BD(e)->tauntCooldown;
		b->tauntReadyTimer = 0;
		break;
	}
}

static void spawnDustJump(Enemy* e, Scene* s)
{
	FX* fx = fxSpawn(s, gSettings.environmentalVFXPath, (Vec3){ pos(e).x, pos(e).y + 0.1f, pos(e).z });
	if (fx) {
		fxPlay(fx, "DustJump");
		fx->obj.flipped = e->c.speed.x < 0;
	}
}

// GetJumpUpAnim and GetLandAnim (Rocksteady's: with its gun out, between blasts)
static bool traagHasShield(const Enemy* e);
static const char* hopJumpUpAnim(const Enemy* e)
{
	if (isTraag(e)) // (GeneralTraag.GetJumpUpAnim)
		return traagHasShield(e) ? "Grabshieldjumpreturn" : "Grabshieldjumpaway";
	return e->boss->gunDrawn ? e->boss->d->gunHopAnim : F(e)->jumpUpAnim;
}
static const char* hopLandAnim(const Enemy* e) { return e->boss->gunDrawn ? e->boss->d->gunLandAnim : F(e)->landAnim; }

static void henchStateHop(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	const char* jumpUpAnim = hopJumpUpAnim(e), *landAnim = hopLandAnim(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->canBePushedBack = false;
		c->canPushbackBeMirrored = false;
		b->hopFinished = false;
		c->localTimer = 0;
		if (fabsf(b->hop.start.x - b->hop.end.x) > 32)
			charSetFlipped(c, b->hop.end.x < b->hop.start.x);
		if (has(e, f->jumpAnticAnim)) {
			play(e, f->jumpAnticAnim);
		} else {
			if (!isBaxter(e)) // (IsFlying: no dust)
				spawnDustJump(e, s);
			play(e, jumpUpAnim);
		}
		c->hasArmor = true;
		break;
	case STEP_TICK:
		if (tweenFinished(&b->hop)) {
			if (landAnim[0] && animIs(e, landAnim)) {
				onHopEnd(e, s);
			} else if (has(e, landAnim)) {
				stopHop(e, s);
				play(e, landAnim);
			} else {
				onHopEnd(e, s);
			}
			break;
		}
		if (!(f->jumpAnticAnim[0] && animIs(e, f->jumpAnticAnim)))
			tweenTick(&b->hop, dt);
		if (b->hop.progress >= 0.5f && animIs(e, jumpUpAnim)) {
			if (has(e, f->jumpPeakAnim))
				play(e, f->jumpPeakAnim);
			else if (has(e, f->jumpFallAnim))
				play(e, f->jumpFallAnim);
		} else if (c->anim.finished) {
			if (f->jumpAnticAnim[0] && animIs(e, f->jumpAnticAnim)) {
				play(e, jumpUpAnim);
				if (!isBaxter(e)) // (IsFlying: no dust)
					spawnDustJump(e, s);
			} else if (f->jumpPeakAnim[0] && animIs(e, f->jumpPeakAnim)) {
				play(e, f->jumpFallAnim);
			}
		}
		charSetPosition(c, b->hop.pos);
		break;
	case STEP_DESTRUCTOR:
		c->hasArmor = false;
		c->canBeMovedByClientAttack = true;
		stopHop(e, s);
		break;
	}
}

static void henchStateStandardAttack(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		if (b->grudgeReactionActive)
			c->hasArmor = true;
		c->currentAttack = b->standardAttack;
		b->stateTimeElapsed = 0;
		b->roamer.attackReady = false;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		c->hasArmor = false;
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void henchStateCharge(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->canBeMovedByClientAttack = false;
		c->affectedByPassiveSpeed = false;
		c->currentAttack = b->chargeAttack;
		if (b->chargePreventUpdateTarget) {
			bossUpdateTarget(e, s);
			b->chargePreventUpdateTarget = false;
		}
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		c->hasAttackLoopTimer = false;
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, c->maxSpeed.z };
		c->collisionMask |= COL_CAMERA;
		b->stateTimeElapsed = 0;
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		if ((charHasCollidedWithPlayfieldOnX(c) || c->col.camera.x != 0) && c->attackState == ATTACK_STATE_DELIVERY) {
			if (isGroundchuck(e)) // OnChargeHitWall
				groundchuckOnChargeHitWall(e);
			else if (isTokka(e))
				tokkaOnChargeHitWall(e);
			else
				changeState(e, s, HENCH_CHARGE_BOUNCE);
			return;
		}
		break;
	case STEP_DESTRUCTOR:
		c->affectedByPassiveSpeed = true; // (CanBeAffectedByPlayfieldPassiveSpeed)
		c->canBeMovedByClientAttack = true;
		bossSetAnimationSpeed(e, 1);
		if (c->nextState != HENCH_CHARGE_BOUNCE)
			stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void henchStateChargeBounce(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR: {
		float cx, cy;
		attackPositionCenter(e, &cx, &cy);
		charSetFlipped(c, pos(e).x < cx);
		c->speed = (Vec3){ c->cls->groundHorizontalBounce.speed * (float)(-charHValue(c)), 0, c->cls->groundVerticalBounce.speed };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ c->cls->groundHorizontalBounce.deceleration, 0, charGravityAccel(c) };
		play(e, BD(e)->chargeImpactAnim);
		scenePlaySound(s, BD(e)->chargeImpactSound);
		sceneCameraShake(s, 3, 3, 0.15f);
		Rect r = { c->box.x + (int)pos(e).x, c->box.y + (int)pos(e).y, c->box.w, c->box.h };
		FX* fx = fxSpawn(s, gSettings.hitVFXPath, (Vec3){ (float)(isFacingRight(e) ? r.x + r.w : r.x), pos(e).y - 0.1f,
		                                                 pos(e).z + c->cls->hitSparkWallOffsetZ });
		if (fx) {
			fxPlay(fx, "Hitsparkwall");
			fx->obj.flipped = c->speed.x < 0;
		}
		b->stateTimeElapsed = 0;
		c->localTimer = 0;
		break;
	}
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (onGround(e) && !animIs(e, BD(e)->chargeRecoveryAnim))
			play(e, BD(e)->chargeRecoveryAnim);
		if (animIs(e, BD(e)->chargeRecoveryAnim)) {
			c->localTimer += dt;
			if (c->localTimer >= BD(e)->chargeRecoveryLoopDuration && c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		stopAction(e, s);
		break;
	}
}

static void henchStateChargeBackfire(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->speed = (Vec3){ 0, 0, c->speed.z };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->accel = (Vec3){ 0, 0, charGravityAccel(c) };
		b->stateTimeElapsed = 0;
		c->localTimer = 0;
		play(e, BD(e)->chargeRecoveryAnim);
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		c->localTimer += dt;
		if (c->localTimer >= BD(e)->chargeBackfireStunDuration)
			changeState(e, s, ENEMY_IDLE);
		break;
	}
}

static void bebopStateBlast(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->blastAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->blastAttack->animLoop);
		charSetFlipped(c, fabsf(b->blastStartPosition[0] - d->attackPositionTopRight[0]) < 32 ||
		                      fabsf(b->blastStartPosition[0] - d->attackPositionBottomRight[0]) < 32);
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		if (b->hasBlastFX && b->blastFX.finished)
			animatorStop(&b->blastFX);
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		if (b->hasBlastFX)
			animatorStop(&b->blastFX);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Rocksteady.TryHandleGrudgeReaction
static bool tryHandleGrudgeReaction(Enemy* e, Scene* s)
{
	if (!isGrudgeReactionAvailable(e))
		return false;
	B(e)->roamer.attackReady = false;
	startGrudgeReaction(e, s);
	applyInterruptedAttackCooldown(e, s);
	B(e)->gunDrawn = false;
	return true;
}

// Rocksteady.StateBlast: one of the blast's three steps (shots facing the middle of the screen).
static void rocksteadyStateBlast(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->blastIndex == 0 ? b->blastAttack : b->blastIndex == BLAST_STEP_COUNT - 1 ? b->blastLastAttack
		                                                                                                : b->blastMidAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, c->currentAttack->animLoop);
		charSetFlipped(c, pos(e).x > s->camera->x + CAMERA_FRAME_W / 2.0f);
		bossSetAnimationSpeed(e, enragedFactor(e));
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		if (tryHandleGrudgeReaction(e, s))
			return;
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static void rocksteadyStateGrenadeRain(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->laserFrenzyAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->laserFrenzyAttack->animLoop);
		bossSetAnimationSpeed(e, enragedFactor(e));
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

static int laserFrenzyWaveCount(const Enemy* e)
{
	return isEnraged(e) ? BD(e)->laserFrenzyWaveCountEnraged : BD(e)->laserFrenzyWaveCountNormal;
}

static void bebopStateLaserFrenzy(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->currentAttack = b->laserFrenzyAttack;
		c->hasAttackLoopTimer = true;
		c->attackLoopTimer = animDurationByName(e, b->laserFrenzyAttack->animLoop) * (float)laserFrenzyWaveCount(e);
		bossUpdateTarget(e, s);
		charFaceObject(c, e->target ? &e->target->c.obj : NULL);
		bossSetAnimationSpeed(e, enragedFactor(e));
		b->stateTimeElapsed = 0;
		break;
	case STEP_TICK:
		b->stateTimeElapsed += dt;
		bossSetAnimationSpeed(e, enragedFactor(e));
		break;
	case STEP_DESTRUCTOR:
		bossSetAnimationSpeed(e, 1);
		stopAction(e, s);
		break;
	}
	baseStateAttack(e, s, step, dt);
}

// Boss.StateGetUp
static void bossStateGetUp(Enemy* e, Scene* s, int step, float dt)
{
	stateGetUp(e, s, step, dt);
	if (step == STEP_CONSTRUCTOR)
		e->c.hasArmor = true;
	else if (step == STEP_DESTRUCTOR)
		e->c.hasArmor = false;
}

// ---- Death (Boss._bossDeathFSM) ----

static void bossDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt);

static void bossDeathChangeState(Enemy* e, Scene* s, uint8_t st)
{
	bossDeathRunState(e, s, B(e)->deathState, STEP_DESTRUCTOR, 0);
	B(e)->deathState = st;
	bossDeathRunState(e, s, st, STEP_CONSTRUCTOR, 0);
}

static void bossDeathStaggering(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ 0, 0, charJumpGravity(c) };
		c->speed = (Vec3){ 0, 0, parisClamp(c->speed.z, 0, charGravityMax(c)) };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) };
		c->collisionMask |= COL_CAMERA;
		b->deathLanded = false;
		if (isBaxter(e)) // (Baxter.BossDeathStateStaggering, after: the game's gravity)
			baxterDeathStaggering(e);
		if (!isOnGround(e) && BD(e)->koFallAnim[0] && has(e, BD(e)->koFallAnim))
			play(e, BD(e)->koFallAnim);
		else
			play(e, F(e)->hitstunAnim);
		b->deathShakeTimer = 0;
		break;
	case STEP_TICK:
		if (isOnGround(e) && !b->deathLanded) {
			if (!gSurvival)
				scenePlaySound(s, BD(e)->bossDeathStaggerStartSound);
			if (F(e)->hitstunAnim[0] && !animIs(e, F(e)->hitstunAnim))
				play(e, F(e)->hitstunAnim);
			float d = gSurvival ? gSurvival->data->bossDeathShakeDuration : BD(e)->bossDeathShakeDuration;
			charStartShake(c, d, BD(e)->bossDeathShakeFrequency, BD(e)->bossDeathShakeAmplitude);
			b->deathShakeTimer = d;
			b->deathLanded = true;
		}
		if (pos(e).z <= -128 && !b->deathLanded) { // (CanDieInPits)
			b->deathShakeTimer = 0;
			b->deathLanded = true;
		}
		if (b->deathLanded) {
			b->deathShakeTimer -= dt;
			if (b->deathShakeTimer <= 0)
				bossDeathChangeState(e, s, BOSS_DEATH_FALLING);
		}
		break;
	case STEP_DESTRUCTOR:
		charStopShake(c);
		break;
	}
}

static void bossDeathFalling(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		c->accel = (Vec3){ d->bossDeathBounceDecelX, 0, charGravityAccel(c) };
		c->speed = (Vec3){ (float)(-charHValue(c)) * d->bossDeathFallImpulseX, 0, d->bossDeathFallImpulseZ };
		c->maxSpeed = (Vec3){ 0, 0, charGravityMax(c) * 1.2f };
		if (d->koFallAnim[0] && has(e, d->koFallAnim))
			play(e, d->koFallAnim);
		b->deathBounceCounter = 0;
		break;
	case STEP_POSTTICK:
		if (c->col.correction.z != 0) { // (HasCollidedWithPlayfieldOnZ)
			if (b->deathBounceCounter == 0) {
				s->freezeFrameDuration = 0.1f;
				spawnDustFX(e, s, "Dustjumplanding", "DustjumpfallingBigcharacters", -0.1f);
				scenePlaySound(s, d->koSound);
				play(e, F(e)->koAnim);
				b->shouldPlayKOVO = true;
			}
			sceneCameraShake(s, 3, 3, 0.5f);
			b->deathBounceCounter++;
			if (b->deathBounceCounter >= d->bossDeathBounceCount) {
				bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
			} else {
				float sx = c->speed.x;
				c->speed = (Vec3){ signf(sx) * fminf(fabsf(sx) * fabsf(d->bossDeathBounceVerticalReboundMultiplierX), d->bossDeathFallImpulseX * 3.0f),
				                   0, d->bossDeathBounceVerticalReboundZ / fmaxf((float)b->deathBounceCounter * d->bossDeathBounceVerticalReboundExtraFactor, 1) };
				if (fabsf(c->speed.x) < d->bossDeathBounceVerticalReboundMinSpeedX) {
					int n = signi(c->speed.x);
					if (n == 0)
						n = !(sceneRandomDouble(s, "Boss.BossDeathStateFalling") < 0.5) ? 1 : -1;
					c->speed.x = (float)n * d->bossDeathBounceVerticalReboundMinSpeedX;
				}
			}
		}
		if (pos(e).z <= -128)
			bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		break;
	}
}

static void bossDeathRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	if (isStatue(e) && st == BOSS_DEATH_STAGGERING && statueDeathStaggering(e, s, step, dt))
		return;
	if (isParadoxShredder(e) && st == BOSS_DEATH_STAGGERING) { // (ParadoxShredder's: straight to the wait)
		if (step == STEP_TICK)
			bossDeathChangeState(e, s, BOSS_DEATH_POST_WAIT);
		return;
	}
	if (B(e)->isTenderizer && tenderizerDeathRunState(e, s, st, step, dt))
		return;
	if (isTempestraBoss(e) && tempestraDeathRunState(e, s, st, step, dt))
		return;
	if (isWingnut(e) && wingnutDeathRunState(e, s, st, step, dt))
		return;
	switch (st) {
	case BOSS_DEATH_STAGGERING: bossDeathStaggering(e, s, step, dt); break;
	case BOSS_DEATH_FALLING:    bossDeathFalling(e, s, step, dt); break;
	default: break;
	}
}

// Boss.StateKO around Enemy.StateKO
static void bossStateKO(Enemy* e, Scene* s, int step, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		// Enemy.StateKO
		e->wantsToReleaseCurrentSlot = true;
		charDie(c);
		charStartDeathFX(c, s); // StartDeath (Baxter's explosion)
		endEnemyDeathFlash(e);
		c->collisionMask &= (uint16_t)~COL_CAMERA;
		c->accel = (Vec3){ 0, 0, c->accel.z };
		c->speed = (Vec3){ 0, 0, fminf(c->speed.z, 0) };
		c->maxSpeed = (Vec3){ 0, 0, fminf(c->maxSpeed.z, 0) };
		c->hasOverrideDecel = false;
		charEnableFallOffBottomIfKO(c);
		play(e, F(e)->koAnim);
		// Boss
		b->deathWaitTimer = 0;
		b->cleanupApplied = false;
		b->postDeathApplied = false;
		bossDeathChangeState(e, s, BOSS_DEATH_STAGGERING);
		// RatKing.StateKO: beaten with Splinter playing (a local player's: INEFFECTIVE!, that player's save)
		if (isRatKing(e))
			for (int i = 0; i < s->playerCount; i++)
				if (!strcmp(s->players[i]->pf->internalName, "Splinter") && playerIsLocal(&s->players[i]->c.obj))
					achievementUnlock(ACH_INEFFECTIVE);
		break;
	case STEP_TICK:
		bossDeathRunState(e, s, b->deathState, STEP_TICK, dt);
		if (!b->cleanupApplied && allBossesKO(s)) {
			c->cameraMarginOverrideX = BD(e)->bossDeathCameraBoundsOffsetHorizontal;
			cleanupSpawnedObjects(e, s, true);
			sceneBroadcast(s, &e->c.obj, MSG_BOSS_DEFEATED, &e->c.obj);
			if (gAudioHooks)
				gAudioHooks->stopMusic(1.5f);
			b->cleanupApplied = true;
		}
		if (b->deathState == BOSS_DEATH_POST_WAIT)
			b->deathWaitTimer += dt;
		if (!isBossDeathCompleted(e) || b->postDeathApplied)
			break;
		b->postDeathApplied = true;
		if (BD(e)->midBoss || (gSurvival && !allowOutroInSurvival(e)))
			e->isActiveInWave = false;
		if (allBossesDeathCompleted(s) && !BD(e)->midBoss && (!gSurvival || allowOutroInSurvival(e))) {
			if (!gSurvival && !isSuperShredder(e)) { // (DelayLevelComplete: Super Shredder's outro cutscene sends it)
				// GameInfo.CreateLevelCompleteInfo: the award (and its winner) for the level complete message
				playersCreateLevelCompleteInfo(s);
				sceneBroadcast(s, &e->c.obj, MSG_LEVEL_COMPLETE, NULL);
				challengesLevelCompleted(s); // (the stage's challenges hear it too, as from a cutscene's)
			}
			changeState(e, s, BOSS_OUTRO);
		}
		break;
	case STEP_POSTTICK:
		bossDeathRunState(e, s, b->deathState, STEP_POSTTICK, dt);
		break;
	case STEP_DESTRUCTOR:
		c->cameraMarginOverrideX = 0;
		// Enemy.StateKO (Revive: bosses can't)
		e->deathFlashState = DEATH_FLASH_NOT_STARTED;
		break;
	}
}

// Enemy.StateKnockdownFall for bosses: no despawning, and the wave keeps them.
static void bossStateKnockdownFall(Enemy* e, Scene* s, int step, float dt)
{
	stateKnockdownFall(e, s, step, dt);
}

static bool bossRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	if (isStatue(e) && statueRunState(e, s, st, step, dt))
		return true;
	if (isLeatherhead(e) && leatherheadRunState(e, s, st, step, dt))
		return true;
	if (B(e)->isTenderizer && tenderizerRunState(e, s, st, step, dt))
		return true;
	if (isDirtbag(e) && dirtbagRunState(e, s, st, step, dt))
		return true;
	if (isGroundchuck(e) && groundchuckRunState(e, s, st, step, dt))
		return true;
	if (isRatKing(e) && ratKingRunState(e, s, st, step, dt))
		return true;
	if (isTempestraBoss(e) && tempestraBossRunState(e, s, st, step, dt))
		return true;
	if (isWingnut(e) && wingnutRunState(e, s, st, step, dt))
		return true;
	if (isMetalhead(e) && metalheadRunState(e, s, st, step, dt))
		return true;
	if (isZorax(e) && zoraxRunState(e, s, st, step, dt))
		return true;
	if (isBaxter(e) && baxterRunState(e, s, st, step, dt))
		return true;
	if (isTraag(e) && traagRunState(e, s, st, step, dt))
		return true;
	if (isChromeDome(e) && cdRunState(e, s, st, step, dt))
		return true;
	if (isSlash(e) && slashRunState(e, s, st, step, dt))
		return true;
	if (isKrang(e) && krangRunState(e, s, st, step, dt))
		return true;
	if (isShredder(e) && shredderRunState(e, s, st, step, dt))
		return true;
	if (isSuperShredder(e) && superShredderRunState(e, s, st, step, dt))
		return true;
	switch (st) {
	case ENEMY_IDLE:              bossStateIdle(e, s, step, dt); return true;
	case ENEMY_GET_UP:            bossStateGetUp(e, s, step, dt); return true;
	case ENEMY_KO:                bossStateKO(e, s, step, dt); return true;
	case ENEMY_KNOCKDOWN_FALL:    bossStateKnockdownFall(e, s, step, dt); return true;
	case BOSS_INTRO:              bossStateIntro(e, s, step, dt); return true;
	case BOSS_OUTRO:              bossStateOutro(e, s, step, dt); return true;
	case HENCH_ROAMING:           henchStateRoaming(e, s, step, dt); return true;
	case HENCH_TAUNT:             henchStateTaunt(e, s, step, dt); return true;
	case HENCH_HOP:               henchStateHop(e, s, step, dt); return true;
	case HENCH_STANDARD_ATTACK:   henchStateStandardAttack(e, s, step, dt); return true;
	case HENCH_CHARGE:            henchStateCharge(e, s, step, dt); return true;
	case HENCH_CHARGE_BOUNCE:     henchStateChargeBounce(e, s, step, dt); return true;
	case HENCH_CHARGE_BACKFIRE:   henchStateChargeBackfire(e, s, step, dt); return true;
	case HENCH_FRIENDLY_FIRE:
		if (step == STEP_TICK && e->c.anim.finished)
			changeState(e, s, ENEMY_IDLE);
		else if (step == STEP_DESTRUCTOR)
			stopAction(e, s);
		return true;
	case BEBOP_BLAST: // (ROCKSTEADY_BLAST)
		if (B(e)->isRocksteady)
			rocksteadyStateBlast(e, s, step, dt);
		else
			bebopStateBlast(e, s, step, dt);
		return true;
	case BEBOP_LASER_FRENZY: // (ROCKSTEADY_GRENADE_RAIN)
		if (B(e)->isRocksteady)
			rocksteadyStateGrenadeRain(e, s, step, dt);
		else
			bebopStateLaserFrenzy(e, s, step, dt);
		return true;
	default:
		return false; // Enemy's own
	}
}

// ---- Hooks from Enemy ----

// BossHenchman.OnHurtEnd
static void bossOnHurtEnd(Enemy* e, Scene* s)
{
	if (isLeatherhead(e)) {
		leatherheadOnHurtEnd(e, s);
		return;
	}
	if (isStatue(e)) { // (Enemy.OnHurtEnd)
		changeState(e, s, ENEMY_IDLE);
		return;
	}
	if (isBaxter(e) && baxterOnHurtEnd(e, s))
		return;
	if (isSuperShredder(e) && ssStunActive(e) && !charIsDead(&e->c)) { // (SuperShredder.OnHurtEnd: stunned still)
		changeState(e, s, 29);
		return;
	}
	if (isChromeDome(e) && cdIsVulnerable(e)) { // (ChromeDome.OnHurtEnd: still vulnerable, back down)
		changeState(e, s, 38);
		return;
	}
	B(e)->specialCurrent = 0;
	if (isParadoxShredder(e)) { // (CanGrudgeOnHurtEnd: not the Paradox Shredder; Enemy.OnHurtEnd)
		changeState(e, s, ENEMY_IDLE);
		return;
	}
	if (isKrang(e) && krangSplitUp(e)) { // (Krang.CanGrudgeOnHurtEnd: not while split up; Enemy's then)
		changeState(e, s, ENEMY_IDLE);
		return;
	}
	if (isGrudgeReactionAvailable(e)) {
		B(e)->roamer.attackReady = false;
		startGrudgeReaction(e, s);
	} else {
		changeState(e, s, ENEMY_IDLE);
	}
	applyInterruptedAttackCooldown(e, s);
}

// Rocksteady.OnAttackEnd (a blast step done: on to the next one), then BossHenchman.OnAttackEnd (Enemy's: back to
// idle)
static void bossOnAttackEnd(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	if (isLeatherhead(e)) {
		leatherheadOnAttackEnd(e, s);
		return;
	}
	if (isStatue(e) && statueOnAttackEnd(e, s))
		return;
	if (isZorax(e) && zoraxOnAttackEnd(e, s))
		return;
	if (isBaxter(e) && baxterOnAttackEnd(e, s))
		return;
	if (isShredder(e) && shredderOnAttackEnd(e, s))
		return;
	if (isParadoxShredder(e) && psOnAttackEnd(e, s)) // (ParadoxShredder.OnAttackEnd: his combo goes on)
		return;
	if (isSuperShredder(e) && tryHandleGrudgeReaction(e, s)) // (SuperShredder.OnAttackEnd: a grudge first)
		return;
	const AttackStats* cur = e->c.currentAttack;
	if (isWingnut(e) && !b->grudgeReactionActive && cur == b->standardAttack) { // (Wingnut.OnAttackEnd)
		startPostGrudgeReaction(e, s);
		return;
	}
	if (b->isTenderizer && tenderizerOnAttackEnd(e, s))
		return;
	if (isDirtbag(e) && cur == b->blastAttack) { // Dirtbag.OnAttackEnd: a poke done, back under (or up, the last)
		b->digNPokeAttackCount++;
		changeState(e, s, b->digNPokeAttackCount >= BD(e)->digNPokeRepeatCount ? 31 : 29);
		return;
	}
	if (b->isRocksteady && cur && (cur == b->blastAttack || cur == b->blastMidAttack || cur == b->blastLastAttack)) {
		if (tryHandleGrudgeReaction(e, s))
			return;
		b->blastIndex++;
		if (b->blastIndex < BLAST_STEP_COUNT) {
			b->gunDrawn = true;
			continueHopToBlast(e, s);
			return;
		}
		b->gunDrawn = false;
	}
	if (e->c.stateChanged)
		return;
	changeState(e, s, ENEMY_IDLE);
	if (B(e)->grudgeReactionActive) {
		e->attackCooldownTimer = GRUDGE_ATTACK_COOLDOWN;
		startPostGrudgeReaction(e, s);
		B(e)->grudgeReactionActive = false;
	}
}

// BossHenchman.OnAttackAnticEnd: the charge aims at its target (within ChargeMaxAngle of straight ahead).
static void bossOnAttackAnticEnd(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	// (BossHenchman's: not Leatherhead's or the statue's, plain Bosses; Leatherhead's big bite is its charge attack)
	if (c->currentAttack == b->chargeAttack && !isLeatherhead(e) && !isStatue(e)) {
		charTurnToFace(c, e->target ? &e->target->c.obj : NULL);
		float vx, vy;
		if (e->target && (e->target->c.obj.pos.x != pos(e).x || e->target->c.obj.pos.y != pos(e).y)) {
			vx = e->target->c.obj.pos.x - pos(e).x;
			vy = e->target->c.obj.pos.y - pos(e).y;
			float inv = 1.0f / (float)sqrt((double)(vx * vx + vy * vy));
			vx *= inv;
			vy *= inv;
		} else {
			vx = isFacingRight(e) ? 1.0f : -1.0f;
			vy = 0;
		}
		const float pi = 3.14159265358979323846f;
		float a = (float)atan2((double)vy, (double)vx); // Vector2.Angle
		if (fabsf(a - pi * 2.0f) < 1.401298e-45f)
			a = 0;
		if (a < 0)
			a = pi * 2.0f + a;
		float m = pi / 180.0f * BD(e)->chargeMaxAngle;
		if (isFacingRight(e)) {
			if (a > m && a < pi)
				a = m;
			else if (a < pi * 2.0f - m && a > pi)
				a = pi * 2.0f - m;
		} else {
			a = parisClamp(a, pi - m, pi + m);
		}
		float dx = (float)cos((double)a), dy = (float)sin((double)a);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		float sp = c->currentAttack->displacement.speed * enragedFactor(e);
		c->speed = (Vec3){ sp * dx, sp * dy, 0 };
		c->maxSpeed = c->speed;
	}
	charOnAttackAnticEnd(c, s);
	// Groundchuck.OnAttackAnticEnd (after BossHenchman's): its charge drifts up or down toward its target
	if ((isGroundchuck(e) || isTokka(e)) && c->currentAttack == b->chargeAttack) // (and Tokka's)
		c->maxSpeed.y = (float)(!b->chargeFaceUp ? 1 : -1) * BD(e)->bullChargeSpeedY;
}

// Boss and BossHenchman's parts of ProcessAttackResult (after Enemy's).
// A projectile of another boss's (BossHenchman's friendly fire)
static bool isOtherBossProjectile(const Enemy* e, const SceneObject* o)
{
	if (!o || o->kind != OBJ_PROJECTILE)
		return false;
	const SceneObject* owner = ((const Projectile*)o)->owner;
	return owner && owner->kind == OBJ_ENEMY && ((const Enemy*)owner)->boss && owner != &e->c.obj;
}

// BossHenchman.ApplyAttack: just hurt by its partner's shots, it ignores the rest for a moment
bool enemyBossIgnoresFriendlyFire(const Enemy* e, const Character* attacker)
{
	return e->boss && isOtherBossProjectile(e, &attacker->obj) && e->boss->friendlyDamageInvulnerabilityTimer > 0;
}

static void bossProcessAttackResult(Enemy* e, const AttackResult* r)
{
	struct BossState* b = B(e);
	if (isLeatherhead(e)) { // (Leatherhead.ProcessAttackResult: a hit toward its grudge)
		if (attackResultDidDamage(r))
			b->grudgeHitReceivedCount++;
		return;
	}
	if (isStatue(e)) // (a Boss: none of BossHenchman's)
		return;
	if (attackResultDidDamage(r) && isOtherBossProjectile(e, attackResultInstigator(r))) {
		b->friendlyDamageInvulnerabilityTimer = BD(e)->friendlyDamageInvulnerabilityDuration;
		b->roamer.timer += BD(e)->friendlyDamageRoamTimeReduction;
	}
	if (attackResultDidDamage(r)) {
		b->grudgeHitReceivedCount++;
		b->tauntReadyTimer = 0;
		b->grudgeTimer = sceneMultiplayerFloat(e->c.scene, isEnraged(e) ? BD(e)->grudgeRememberDurationEnraged
		                                                                 : BD(e)->grudgeRememberDurationNormal);
	}
}

// Bebop.OnAttackOutcome and Rocksteady's (after the base's): a standard attack that hurt calls its partner in for a
// taunt; two charges running into each other both backfire
static void bebopPairOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	if (!attackResultDidDamage(r))
		return;
	if (c->currentAttack == b->standardAttack && b->partner &&
	    currentActionTimeEstimate(b->partner) < BD(e)->teamUpWaitForPartnerDuration) {
		startTeamUpRequest(e, 0xFF, b->partner, ACTION_TAUNT, BD(e)->teamUpWaitForPartnerDuration, 0xFF); // (no state of its own)
	} else if (c->state == HENCH_CHARGE && r->victim && r->victim->kind == OBJ_ENEMY && ((Enemy*)r->victim)->boss &&
	           !isLeatherhead((Enemy*)r->victim) && !isStatue((Enemy*)r->victim) && // (a BossHenchman's IsInChargeAttack)
	           ((Enemy*)r->victim)->c.state == HENCH_CHARGE) {
		c->cvt->hurt(c, s, &c->currentAttackDamage);
		changeState(e, s, HENCH_CHARGE_BACKFIRE); // StartChargeBackfire
		if (!isTokka((Enemy*)r->victim)) // (Tokka.StartChargeBackfire: nothing; survival puts Tokka in their waves)
			changeState((Enemy*)r->victim, s, HENCH_CHARGE_BACKFIRE);
	}
}

// BossHenchman.IsCurrentlyArmored's addition
static bool bossIsArmoredExtra(const Character* c)
{
	const Enemy* e = (const Enemy*)c;
	if (e->boss && isLeatherhead(e))
		return lhIsGrudgeReactionAvailable(e);
	if (isKrangTorso(e)) // (KrangTorso.IsCurrentlyArmored)
		return ktIsArmoredExtra(e);
	if (e->boss && isSuperShredder(e) && ssInvincible(e) && c->state != 29 && c->state != 30) // (his mutagen)
		return true;
	return e->boss && isGrudgeReactionAvailable(e);
}

// HealthBlinkBoss.Tick: the boss pulses red as its health drops (faster lower down, fastest while staggering to
// its death, none once it falls), unless another flash is showing.
static void tickHealthBlink(Enemy* e)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	int rate; // 0 off, then standard, faster, fastest
	float hpRatio = c->maxHP == 0 ? 0 : (float)c->hp / (float)c->maxHP;
	if (b->deathState == BOSS_DEATH_STAGGERING)
		rate = 3;
	else if (b->deathState == BOSS_DEATH_FALLING || b->deathState == BOSS_DEATH_POST_WAIT)
		rate = 0;
	else if (hpRatio <= gSettings.bossHealthBlinkFastestHPRatio)
		rate = 3;
	else if (hpRatio <= gSettings.bossHealthBlinkFasterHPRatio)
		rate = 2;
	else if (hpRatio <= gSettings.bossHealthBlinkStandardHPRatio)
		rate = 1;
	else
		rate = 0;
	const FlashAnim* anim = rate && gBossHealthBlink[rate - 1].count > 0 ? &gBossHealthBlink[rate - 1] : NULL;
	TintedFlash* f = &c->flash;
	bool blinking = f->active && f->anim && (f->anim == &gBossHealthBlink[0] || f->anim == &gBossHealthBlink[1] ||
	                                         f->anim == &gBossHealthBlink[2]);
	if (anim && (!f->active || (blinking && f->anim != anim)))
		charStartTintedFlash(c, anim, FLASH_LOOP);
	else if (!anim && f->active && blinking)
		flashStop(f); // StopTintedFlashEffect
}

// Boss.Tick, BossHenchman.Tick and Bebop.Tick's parts (after Enemy.Tick).
static void bossTick(Enemy* e, Scene* s, float dt)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	// Boss
	tickHealthBlink(e);
	const LvlBoss* bd = BD(e);
	if (gAudioHooks && strcmp(bd->musicLow, bd->music) != 0 && !strcmp(gAudioHooks->currentMusic(), bd->music) &&
	    averageBossHPRatio(s) <= gSettings.bossHealthBlinkStandardHPRatio && bd->shouldChangeMusic && !charIsDead(c)) {
		gAudioHooks->stopMusic(0);
		gAudioHooks->playMusic(bd->musicLow, bd->musicLowIntro, true, false, 1);
	}
	if (b->shouldPlayKOVO && !(gAudioHooks && gAudioHooks->isPlaying(gAudioHooks->find(bd->bossDeathStaggerStartSound)))) {
		scenePlaySound(s, bd->koVOSound);
		b->shouldPlayKOVO = false;
	}
	if (canUpdateSummons(e))
		updateSummons(e, s, dt);
	if (isLeatherhead(e)) {
		leatherheadTick(e, dt);
		return;
	}
	if (isStatue(e)) {
		statueTick(e, s, dt);
		return;
	}
	// BossHenchman
	if (b->friendlyDamageInvulnerabilityTimer > 0)
		b->friendlyDamageInvulnerabilityTimer -= dt;
	if (!isInStateKO(c)) {
		if (!isInStateHurt(c) && !isInStateKnockdown(c))
			updateProximity(e, s, dt);
		if (b->currentPattern == PATTERN_ROAM)
			b->roamer.timer += dt;
		b->reactionCooldownTimer -= dt;
		b->tauntReadyTimer -= dt;
		b->tauntCooldownTimer -= dt;
		if (c->state != ENEMY_GET_UP && c->state != ENEMY_HURT && c->state != ENEMY_KNOCKDOWN_FALL)
			b->grudgeTimer -= dt;
		b->lastIsGrudgeReactionAvailable = isGrudgeReactionAvailable(e);
	}
	// Bebop (Wingnut's effect: its own Tick, while it shows)
	if (b->hasBlastFX && !isWingnut(e))
		animatorTick(&b->blastFX, dt);
	if (isWingnut(e))
		wingnutTick(e, dt);
	if (b->isTenderizer)
		tenderizerTick(e, s, dt);
	if (isRatKing(e))
		ratKingTick(e, dt);
	if (isTempestra(e))
		tempestraTick(e, s);
	if (isMetalhead(e))
		metalheadTick(e);
	if (isZorax(e))
		zoraxTick(e, s, dt);
	if (isBaxter(e))
		baxterTick(e, dt);
	if (isChromeDome(e))
		cdTick(e, dt);
	if (isShredder(e))
		shredderTick(e, s, dt);
	if (isSuperShredder(e))
		superShredderTick(e, s, dt);
}

// Boss.Reset, BossHenchman.Reset and Bebop.Reset (after Enemy's).
static void bossReset(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	// Boss
	c->collisionMask |= COL_CAMERA;
	b->deathState = BOSS_DEATH_NOT_DEAD; // (SetState: no constructor)
	cleanupSpawnedObjects(e, s, false);
	b->summonOptionCount = 0;
	b->summonIndex = 0;
	b->summonHPRatio = -1;
	b->summonCooldownTimer = sceneRandomFloat(s, "Boss.Reset", d->initialSummonCooldown.min, d->initialSummonCooldown.max);
	b->summonOnceCompleted = false;
	b->activeSummonCount = 0;
	b->shouldPlayKOVO = false;
	b->hudStarted = false;
	b->hudGaugeHidden = false;
	for (int i = 0; gBossGroups && i < d->summonCount; i++) {
		int gi = summonGroup(d, i);
		if (gi < 0 || gi >= gBossGroups->groupCount)
			continue;
		const LvlGroup* g = &gBossGroups->groups[gi];
		for (int k = 0; k < g->memberCount; k++) {
			SceneObject* o = sceneLevelObject(s, gBossGroups->members[g->firstMember + k]);
			if (o) {
				o->startActive = false;
				sceneSetActive(s, o, false);
			}
		}
	}
	charSetState(c, s, BOSS_INTRO);
	b->sentCompletionScreenRequest = false;
	if (isLeatherhead(e)) {
		leatherheadReset(e, s);
		return;
	}
	if (isStatue(e)) {
		statueReset(e, s);
		return;
	}
	// BossHenchman
	b->currentPattern = PATTERN_ROAM;
	e->currentAttackReach = bossAttackReach(e, b->standardAttack);
	b->grudgeReactionActive = false;
	b->lastIsGrudgeReactionAvailable = false;
	b->grudgeHitReceivedCount = 0;
	b->reactionCooldownTimer = 0;
	b->proximityActivateTimer = 0;
	b->proximityClearTimer = 0;
	b->proximityReactionReady = false;
	b->proximityNearbyCount = 0;
	b->tauntCooldownTimer = 0;
	b->tauntReadyTimer = 0;
	b->friendlyDamageInvulnerabilityTimer = 0;
	b->grudgeTimer = 0;
	b->specialAttacksCompleted = 0;
	b->specialAttackRepeatCounter = 0;
	b->specialCurrent = 0;
	b->specialRandomPrevious = 0;
	b->specialRandomDuplicateCounter = 0;
	b->standardAttackCount = 0;
	roamerReset(&b->roamer);
	b->roamer.slotsToAcquire = SLOT_ATTACK | SLOT_WAIT;
	resetTeamUp(b);
	b->superSpecialRequirementCount = 0;
	rollSuperSpecialRequirement(e, s, -1);
	// Bebop
	if (b->hasBlastFX) {
		animatorReset(&b->blastFX);
		animatorStop(&b->blastFX);
	}
	// Rocksteady
	b->gunDrawn = false;
	if (b->isTenderizer)
		tenderizerReset(e, s);
	if (isDuo(e))
		duoReset(e, s);
	if (isBebopPair(e)) { // (Bebop.Reset: the scene's first Rocksteady; Rocksteady.Reset: its first Bebop)
		b->partner = NULL;
		for (int i = 0; i < s->objectCount && !b->partner; i++) {
			SceneObject* o = s->objects[i];
			if (o->kind == OBJ_ENEMY && o != &e->c.obj && (isBebop(e) ? isRocksteady((Enemy*)o) : isBebop((Enemy*)o)))
				b->partner = (Enemy*)o;
		}
	}
	if (isRatKing(e))
		ratKingReset(e);
	if (isTempestraBoss(e))
		tempestraBossReset(e, s);
	if (isWingnut(e))
		wingnutReset(e, s);
	if (isMetalhead(e))
		metalheadReset(e);
	if (isZorax(e))
		zoraxReset(e);
	if (isBaxter(e))
		baxterReset(e, s);
	if (isTraag(e))
		traagReset(e, s);
	if (isChromeDome(e))
		cdReset(e, s);
	if (isSlash(e))
		slashReset(e);
	if (isKrang(e))
		krangReset(e, s);
	if (isShredder(e))
		shredderReset(e, s);
	if (isSuperShredder(e))
		superShredderReset(e, s);
}

// Rocksteady.GetIdleAnim: with its gun out, between blasts.
// (Tempestra's: virtual or not)
static const char* bossIdleAnim(const Enemy* e)
{
	if (isTempestra(e))
		return tempestraIdleAnim(e);
	if (isKrang(e))
		return krangIdleAnim(e);
	return e->boss->gunDrawn ? e->boss->d->gunIdleAnim : e->c.cls->idleAnim;
}

// Rocksteady.ProcessMessage (25: one of its projectiles hit): a grenade that hurt a player makes it want to taunt.
void enemyOnProjectileHit(Enemy* e, const Projectile* p, const AttackResult* r)
{
	struct BossState* b = e->boss;
	if (!b || !b->isRocksteady || !b->laserFrenzyAttack)
		return;
	if (attackResultDidDamage(r) && p->currentAttack == attackAt(e->c.scene->attacks, b->laserFrenzyAttack->projectileAttack) &&
	    r->victim && r->victim->kind == OBJ_PLAYER && b->tauntCooldownTimer <= 0)
		b->tauntReadyTimer = BD(e)->tauntRememberDuration;
}

// Bebop.AnimationMessageReceived: the laser frenzy's shot directions and the blast's charging effect.
static bool bossOnAnimationEvent(Enemy* e, const char* event, const char** forward)
{
	if (B(e)->isRocksteady || isBaxter(e)) // (Bebop's: Baxter is a plain BossHenchman)
		return false;
	static const struct { const char* name; float dir; } shots[] = {
		{ "ShootR", 0.0f }, { "ShootDR", 3.14159265358979323846f / 4.0f }, { "ShootD", 3.14159265358979323846f / 2.0f },
		{ "ShootDL", 3.14159265358979323846f * 3.0f / 4.0f }, { "ShootL", 3.14159265358979323846f },
		{ "ShootUL", 3.926991f }, { "ShootU", 4.712389f }, { "ShootUR", 5.4977875f },
	};
	for (unsigned i = 0; i < sizeof(shots) / sizeof(shots[0]); i++)
		if (!strcmp(event, shots[i].name)) {
			B(e)->laserFrenzyShotDirection = shots[i].dir;
			*forward = "Shoot";
			return false;
		}
	if (!strcmp(event, "ShowChargeFX")) {
		struct BossState* b = B(e);
		if (b->hasBlastFX) {
			animatorSetAnim(&b->blastFX, b->blastFXCharging);
			animatorReplay(&b->blastFX);
		}
		return true;
	}
	return false;
}

// ParisMath.Vector2FromAngle
static void vec2FromAngle(float a, float* x, float* y)
{
	*x = (float)cos((double)a);
	*y = (float)sin((double)a);
	if (fabsf(*x) < 1e-07f)
		*x = 0;
	if (fabsf(*y) < 1e-07f)
		*y = 0;
}

// Vector2.Angle (ParisMath)
static float vec2Angle(float x, float y)
{
	const float twoPi = 3.14159265358979323846f * 2.0f;
	float a = (float)atan2((double)y, (double)x);
	if (fabsf(a - twoPi) < 1.401298e-45f)
		a = 0;
	if (a < 0)
		a = twoPi + a;
	return a;
}

// Rocksteady.ShootProjectileAttack: the blast's spread (more shots fanning out on either side), and the grenade
// rain (a handful thrown all around). False for its other projectiles.
static bool rocksteadyShoot(Enemy* e, Scene* s, const AttackStats* pa)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const LvlBoss* d = BD(e);
	const float pi = 3.14159265358979323846f;
	if (b->blastAttack && pa == attackAt(s->attacks, b->blastAttack->projectileAttack)) {
		Vec3 p = charProjectileSpawnPosition(c);
		Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 };
		float a = vec2Angle(dir.x, dir.y);
		projectileSpawn(s, &c->obj, pa, p, dir);
		for (int i = 0; (float)i < d->blastSpreadCount - 1.0f; i++) {
			float x, y;
			vec2FromAngle(a + (float)((i / 2 + 1) * (i % 2 != 0 ? 1 : -1)) * (pi / 180.0f * d->blastSpreadAngle), &x, &y);
			projectileSpawn(s, &c->obj, pa, p, (Vec3){ x, y, dir.z });
		}
		return true;
	}
	if (b->laserFrenzyAttack && pa == attackAt(s->attacks, b->laserFrenzyAttack->projectileAttack)) {
		Vec3 p = charProjectileSpawnPosition(c);
		int n = sceneRandomInt(s, "Rocksteady.ShootProjectileAttack", (int)d->grenadeRainGrenadeCount.min,
		                       (int)d->grenadeRainGrenadeCount.max); // (Range.GetRandomInt)
		float a = sceneRandomFloat(s, "Rocksteady.ShootProjectileAttack", 0, pi * 2.0f);
		for (int j = 0; j < n; j++) {
			float r = sceneRandomFloat(s, "Rocksteady.ShootProjectileAttack", 0.8f, 1.2f);
			float z = sceneRandomFloat(s, "Rocksteady.ShootProjectileAttack", 0.8f, 1.2f);
			float x, y;
			vec2FromAngle(a, &x, &y);
			projectileSpawn(s, &c->obj, pa, p, (Vec3){ x * r, y * r, z });
			a += sceneRandomFloat(s, "Rocksteady.ShootProjectileAttack", pi / 4.0f, pi / 2.0f);
		}
		return true;
	}
	return false;
}

// Character.ShootProjectileAttack with Bebop.GetProjectileSpawnDirection (or Rocksteady's own).
static void bossShoot(Enemy* e, Scene* s)
{
	struct BossState* b = B(e);
	Character* c = C(e);
	const AttackStats* cur = c->currentAttack;
	if (!cur || cur->projectileAttack < 0)
		return;
	const AttackStats* pa = attackAt(s->attacks, cur->projectileAttack);
	if (b->isRocksteady && rocksteadyShoot(e, s, pa))
		return;
	if (groundchuckShoot(e, s, pa))
		return;
	if (isMetalhead(e) && metalheadShoot(e, s, pa))
		return;
	Vec3 dir = { isFacingRight(e) ? 1.0f : -1.0f, 0, 1 };
	if (isSuperShredder(e) && superShredderShoot(e, s, pa, dir))
		return;
	if (isZorax(e) && zoraxShotDirection(e, s, pa, &dir)) {
		projectileSpawn(s, &c->obj, pa, charProjectileSpawnPosition(c), dir);
		return;
	}
	if (b->laserFrenzyAttack && pa == attackAt(s->attacks, b->laserFrenzyAttack->projectileAttack)) {
		float dx = (float)cos((double)b->laserFrenzyShotDirection), dy = (float)sin((double)b->laserFrenzyShotDirection);
		if (fabsf(dx) < 1e-07f)
			dx = 0;
		if (fabsf(dy) < 1e-07f)
			dy = 0;
		dir = (Vec3){ isFacingRight(e) ? dx : -dx, dy, 0 };
	}
	projectileSpawn(s, &c->obj, pa, isStatue(e) ? statueProjectileSpawnPosition(e) : charProjectileSpawnPosition(c), dir);
}

void enemyInitBoss(Enemy* e, const LvlBoss* data, const AnimSet* blastFXSet, const AttackList* attacks)
{
	struct BossState* b = SNAP_CALLOC(1, struct BossState);
	if (!b)
		return;
	e->boss = b;
	b->d = data;
	b->standardAttack = attackAt(attacks, data->standardAttack);
	b->chargeAttack = attackAt(attacks, data->chargeAttack);
	b->blastAttack = attackAt(attacks, data->blastAttack);
	b->laserFrenzyAttack = attackAt(attacks, data->laserFrenzyAttack);
	b->isRocksteady = F(e)->kind == ENEMY_ROCKSTEADY;
	b->blastMidAttack = attackAt(attacks, data->blastMidAttack);
	b->blastLastAttack = attackAt(attacks, data->blastLastAttack);
	if (F(e)->kind == ENEMY_TENDERIZER)
		tenderizerSetup(e, attacks);
	if (F(e)->kind == ENEMY_WINGNUT)
		wingnutInit(e);
	if (F(e)->kind == ENEMY_LEATHERHEAD)
		leatherheadInit(e);
	if (F(e)->kind == ENEMY_METALHEAD)
		metalheadInit(e);
	if (F(e)->kind == ENEMY_ZORAX)
		zoraxInit(e);
	if (F(e)->kind == ENEMY_BAXTER)
		baxterInit(e, attacks);
	if (F(e)->kind == ENEMY_GENERAL_TRAAG)
		traagInit(e, attacks);
	if (F(e)->kind == ENEMY_SLASH)
		slashInit(e, attacks);
	if (F(e)->kind == ENEMY_KRANG)
		krangInit(e, attacks);
	if (F(e)->kind == ENEMY_SHREDDER)
		shredderInit(e, attacks);
	if (F(e)->kind == ENEMY_SUPER_SHREDDER || F(e)->kind == ENEMY_PARADOX_SHREDDER)
		superShredderInit(e, attacks);
	if (F(e)->kind == ENEMY_STATUE_OF_TYRANNY) { // (its effect's set, not an overlay)
		statueInit(e, attacks, blastFXSet);
		statueHookEvents(e);
		blastFXSet = NULL;
	}
	if (F(e)->kind == ENEMY_CHROME_DOME) { // (his POV view's set, not an overlay)
		cdInit(e, attacks, blastFXSet);
		blastFXSet = NULL;
	}
	roamerSetup(e);
	if (blastFXSet) {
		animatorInit(&b->blastFX, blastFXSet);
		b->hasBlastFX = true;
		b->blastFXCharging = animFind(blastFXSet, data->blastFXChargingAnimation);
	}
	e->c.cls = &e->cls; // (KnockdownThreshold and the rest come with the class)
}

void enemyFreeBoss(Enemy* e)
{
	if (e->boss) {
		SNAP_FREE(e->boss->wing);
		SNAP_FREE(e->boss->lh);
		SNAP_FREE(e->boss->mh);
		SNAP_FREE(e->boss->zx);
		SNAP_FREE(e->boss->bx);
		SNAP_FREE(e->boss->traag);
		SNAP_FREE(e->boss->cd);
		SNAP_FREE(e->boss->slash);
		SNAP_FREE(e->boss->krang);
		SNAP_FREE(e->boss->shredder);
		statueFree(e);
		superShredderFree(e);
	}
	SNAP_FREE(e->boss);
	e->boss = NULL;
	SNAP_FREE(e->roamer);
	e->roamer = NULL;
	SNAP_FREE(e->blimp);
	e->blimp = NULL;
	SNAP_FREE(e->mm3);
	SNAP_FREE(e->shield);
	e->shield = NULL;
	e->mm3 = NULL;
}

const Animator* enemyBossOverlay(const Enemy* e)
{
	if (!e->boss || !e->boss->hasBlastFX || !e->boss->blastFX.visible)
		return NULL;
	return &e->boss->blastFX;
}

bool enemyIsBoss(const Enemy* e) { return e->boss != NULL; }

bool enemyBossOverlayBehind(const Enemy* e) { return e->boss && e->boss->bx; } // (Baxter: his shield, Character's overlay)


int enemyBossAttacks(const Enemy* e, const AttackList* attacks, const AttackStats** out)
{
	const struct BossState* b = e->boss;
	if (!b || !b->d)
		return 0;
	const LvlBoss* d = b->d;
	const int32_t a[] = {
		d->standardAttack, d->chargeAttack, d->blastAttack, d->laserFrenzyAttack, d->blastMidAttack,
		d->blastLastAttack, d->bodyAttack, d->machineGunAttack, d->dynamiteAttack, d->rollOverAttack,
		d->grabAnticAttack, d->grabSwingAroundAttack, d->ratKingThrowAttack, d->playerSlidingKickAttack,
		d->mhPunchDiagonalAttack, d->mhPunchHorizontalAttack, d->mhMissileDudAttack, d->mhShieldAttack,
		d->zxLaserBlastAttack, d->bxShootAttack, d->traagShootAttack, d->cdMissileLaunchAttack, d->cdPunchAttack,
		d->slashShellDefenseAttack, d->slashBoulderThrowAttack, d->slashSpikeFallAttack, d->krangRocketPunchAttack,
		d->shSlash2Attack, d->shSlash3Attack, d->shSavateAttack, d->shSavateReboundAttack, d->shThunderAttack,
		d->stPoundWaveAttack, d->stTiaraLaserAttack, d->stMaraPalmsAttack, d->stBallisticScreamAttack,
		d->ssBurstAttack, d->ssMutagenAttack, d->ssGrabAnticAttack, d->ssThrowAttack
	};
	_Static_assert(sizeof(a) / sizeof(a[0]) == ENEMY_MAX_BOSS_ATTACKS, "ENEMY_MAX_BOSS_ATTACKS");
	for (int i = 0; i < ENEMY_MAX_BOSS_ATTACKS; i++)
		out[i] = attackAt(attacks, a[i]);
	return ENEMY_MAX_BOSS_ATTACKS;
}
