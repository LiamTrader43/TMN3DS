// Replays a whole-stage trace of the original game (TMNTExtract `scene`, TSCN v3 plus its TRNG random draw
// log) through the port's scene and compares every character, frame by frame.
//
//   scene_test <romfsDir> <stage.stg> <level.lvl> <character> <trace.scn> <trace.rng> [frames] [-v]
//
// The game's random draws come from one generator shared by everything, including parts the port doesn't
// have yet (particles, sounds, effects). So each call site gets its own queue of the values the game drew
// there, in order, and the test also checks that each ported call site draws as often as the game's.
// What the port can't run yet comes from the trace: the player and camera during cutscenes, and the
// wave-blocking state of cutscene players and spawners.
//
// The snapshot (source/snapshot.h, joining a co-op game in progress): SCNSNAP=<frame> SCNSNAPFILE=<file> writes the whole
// state after that frame (SCNSNAPEXIT=1: and stops there); SCNRESTORE=<file> loads the stage as usual, takes that state in
// place of its own and goes on from the frame after, compared as ever (tools/snapshot/run_snaptest.sh). SCNSNAPDUMP=<dir>:
// the program's statics as the snapshot left them (host.bin, join.bin; tools/snapshot/staticdiff.py compares them).
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lz11.h"
#include "../../include/stage_format.h"
#include "../../source/camblock.h"
#include "../../source/challenge.h"
#include "../../source/enemy.h"
#include "../../source/player.h"
#include "../../source/settings.h"
#include "../../source/breakable.h"
#include "../../source/projectile.h"
#include "../../source/spawner.h"
#include "../../source/trigger.h"
#include "../../source/fx.h"
#include "../../source/particles.h"
#include "../../source/cutscene.h"
#include "../../source/pickup.h"
#include "../../source/spawncoord.h"
#include "../../source/hazard.h"
#include "../../source/autoscroll.h"
#include "../../source/statichazard.h"
#include "../../source/roomexit.h"
#include "../../source/stageroom.h"
#include "../../source/minigame.h"
#include "../../source/exotic.h"
#include "../../source/howtoplay.h"
#include "../../source/survival.h"
#include "../../source/snapshot.h"

// A recording kept xz-compressed (path.xz: extracted/scene's are, about 200 times smaller), unpacked on the way in by
// tools/scene_test/unxz.py: its unpacked size first (8 bytes), then the data
static void* readXz(const char* xz, size_t* size)
{
	char cmd[1200];
	snprintf(cmd, sizeof(cmd), "py tools/scene_test/unxz.py \"%s\"", xz);
	FILE* p = _popen(cmd, "rb");
	uint64_t n = 0;
	if (!p || fread(&n, 8, 1, p) != 1) {
		fprintf(stderr, "can't unpack %s (py tools/scene_test/unxz.py, from the repository's root)\n", xz);
		exit(2);
	}
	*size = (size_t)n;
	uint8_t* d = malloc(*size + 1);
	if (!d) {
		fprintf(stderr, "out of memory reading %s\n", xz);
		exit(2);
	}
	for (size_t done = 0; done < *size;) {
		size_t k = fread(d + done, 1, *size - done > (1u << 24) ? (1u << 24) : *size - done, p);
		if (!k) {
			fprintf(stderr, "%s unpacked short\n", xz);
			exit(2);
		}
		done += k;
	}
	if (_pclose(p) != 0) {
		fprintf(stderr, "unpacking %s failed\n", xz);
		exit(2);
	}
	return d;
}

static void* readAll(const char* path, size_t* size)
{
	FILE* f = fopen(path, "rb");
	if (!f) {
		char xz[1024];
		snprintf(xz, sizeof(xz), "%s.xz", path);
		FILE* t = fopen(xz, "rb");
		if (t) {
			fclose(t);
			return readXz(xz, size);
		}
		fprintf(stderr, "can't open %s\n", path);
		exit(2);
	}
	_fseeki64(f, 0, SEEK_END); // (64-bit offsets: a long stage's trace runs past 2 GB)
	*size = (size_t)_ftelli64(f);
	_fseeki64(f, 0, SEEK_SET);
	uint8_t* d = malloc(*size + 1);
	if (!d) {
		fprintf(stderr, "out of memory reading %s\n", path);
		exit(2);
	}
	for (size_t done = 0; done < *size;) { // (in chunks)
		size_t n = *size - done > (1u << 30) ? (1u << 30) : *size - done;
		if (fread(d + done, 1, n, f) != n)
			exit(2);
		done += n;
	}
	fclose(f);
	return d;
}

// ---- Random draw log: a queue per call site (the first game method of its recorded stack) ----

#define MAX_KEYS 512

typedef struct {
	char      key[96];
	uint32_t* values;
	int*      frames;
	int       count, next;
	bool      used;            // the port draws here
	int       portThisFrame;   // the queue position at the start of the frame
} SiteQueue;

static SiteQueue gQueues[MAX_KEYS];
static int gQueueCount;
static bool gRandomError;
static int gFrame;
static bool gInSetup = true; // (until the first frame: the setup's resets)

// SCNSOUNDS=1: every sound the port plays, by frame (printing only: no random draws).
static void printSound(const char* name) { printf("  frame %d: sound %s\n", gFrame, name); }

static SiteQueue* queueFor(const char* key, bool create)
{
	for (int i = 0; i < gQueueCount; i++)
		if (!strcmp(gQueues[i].key, key))
			return &gQueues[i];
	if (!create || gQueueCount >= MAX_KEYS)
		return NULL;
	SiteQueue* q = &gQueues[gQueueCount++];
	memset(q, 0, sizeof(*q));
	snprintf(q->key, sizeof(q->key), "%s", key);
	return q;
}

// The game's JIT inlines some methods once it recompiles them mid-run, after which their draws show the
// caller as the first frame of the stack. These stacks belong to the inlined method.
static const struct {
	const char* stack;  // the recorded stack, from its start
	const char* site;   // the method that draws
} kInlined[] = {
	// Attack states' destructors (their only draws are StopAttack's), inlined into the state or into the FSM.
	{ "EnemySpawn.StateJumpKick < FSM.ChangeState", "Enemy.StopAttack" },
	{ "Mouser.StateCharge < FSM.ChangeState", "Enemy.StopAttack" },
	{ "RatKing.StateGrabAntic < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttackDefault < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttack2 < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateAttackFinisher < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateQuickMeleeAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateCounterAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "EnemySpawn.StateGroundPound < FSM.ChangeState", "Enemy.StopAttack" },
	{ "Enemy.BaseStateAttack < FSM.ChangeState", "Enemy.StopAttack" },
	// FootJetpack.StartIdleMovement, inlined into the FSM (run in, then pending: its only draw there).
	{ "FSM.ChangeState < EnemySpawn.StateRunIn", "FootJetpack.StartIdleMovement" },
	{ "FSM.ChangeState", "Enemy.StopAttack" },
	// The camera's shake, inlined into its PostTick.
	{ "GameCamera2d.PostTick", "GameCamera2d.UpdateCameraShake" },
	// FX.Reset, inlined into the pool's SpawnObject late in the run.
	{ "GameObjectPoolManager.SpawnObject", "FX.Reset" },
	// Helpers.Shuffle, inlined into GameInfo.SelectRandomizedFX.
	{ "GameInfo.SelectRandomizedFX", "Helpers.Shuffle" },
	// Enemy.StopAttack, inlined into RoadkillRodney's attack loop late in the run.
	{ "RoadkillRodney.StateAttackLoop", "Enemy.StopAttack" },
	{ "RoadkillRodneySurvival.StateGrenadeDrop < FSM.ChangeState", "Enemy.StopAttack" },
	{ "RoadkillRodney.StateLassoAttack", "Enemy.StopAttack" },
	{ "RoadkillRodney.StateLassoGrab", "Enemy.StopAttack" },
	{ "FootAxe.StateAttackDefault", "Enemy.StopAttack" },
	{ "Rocksteady.StateBlast", "Enemy.StopAttack" },
	{ "BossHenchman.StateStandardAttack < FSM.ChangeState", "Enemy.StopAttack" },
	{ "BossHenchman.StateStandardAttack < Tenderizer.StateStandardAttack", "Enemy.StopAttack" },
	{ "Rocksteady.StateGrenadeRain", "Enemy.StopAttack" },
	{ "Rahzar.StateBurp < FSM.ChangeState", "Enemy.StopAttack" },
	// (Wingnut's dive ending: its BaseStateAttack's StopAttack, inlined into the state it leaves)
	{ "Wingnut.StateDiveAttack < FSM.ChangeState < Wingnut.StateDiveAttack", "Enemy.StopAttack" },
	// (FootSpear's charge left: its StopAttack, inlined into the state's destructor)
	{ "FootSpear.StateCharge < FSM.ChangeState", "Enemy.StopAttack" },
	// GroupHorizontalWanderManager.GetToken, inlined into Buzzer.StateIdle late in the run.
	{ "Buzzer.StateIdle", "GroupHorizontalWanderManager.GetToken" },
	{ "RoadkillRodney.StateIdle", "GroupHorizontalWanderManager.GetToken" }, // (survival's, late in the run)
	// (Boss.Reset's own draw, inlined into BossHenchman.Reset late in a survival run (Tokka, Rahzar, the Paradox
	// Shredder); its Enemy.Reset's into Boss.Reset. BossHenchman.Reset draws nothing itself.)
	{ "BossHenchman.Reset", "Boss.Reset" },
};

// The particle systems' draws all happen within a ParticleFX's tick, in one fixed order; the game's JIT
// inlines those methods into each other partway through the run, so they share one queue (which also checks
// their order).
static const char* particleKey(const char* site)
{
	return !strncmp(site, "Particle", 8) ? "Particles" : site;
}

// The queue key for a recorded stack: its first method (or the inlined one it stands for).
static const char* siteKey(char* stack)
{
	for (unsigned i = 0; i < sizeof(kInlined) / sizeof(kInlined[0]); i++)
		if (!strncmp(stack, kInlined[i].stack, strlen(kInlined[i].stack)))
			return kInlined[i].site;
	// Any enemy's attack state left (its destructor's only draws are StopAttack's), inlined into the FSM.
	char* lt = strstr(stack, " < ");
	const char* dot = strchr(stack, '.');
	if (lt && dot && dot < lt && (!strncmp(dot, ".StateAttack", 12) || !strncmp(dot, ".StatePokeAttack", 16)) &&
	    !strncmp(lt, " < FSM.ChangeState", 18))
		return "Enemy.StopAttack";
	if (lt)
		*lt = 0;
	return particleKey(stack);
}

static uint32_t* gHidden;
static int* gHiddenFrames, *gHiddenFirstFrames; // (between the recorded draws either side: their frames)
static int gHiddenCount, gHiddenNext;
static bool gHiddenValid;

static void loadRandomLog(const char* path)
{
	size_t size;
	uint8_t* d = readAll(path, &size);
	if (((uint32_t*)d)[0] != 0x474E5254u) {
		fprintf(stderr, "%s: not a TRNG log\n", path);
		exit(2);
	}
	// First pass: find the site table at the end.
	size_t p = 8;
	while (*(int32_t*)(d + p) != -1)
		p += 12;
	size_t recordsEnd = p;
	p += 4;
	int nsites = *(int32_t*)(d + p);
	p += 4;
	SiteQueue** siteQueue = calloc((size_t)nsites, sizeof(*siteQueue));
	// (The game labels its setup's draws and its first tick's both frame 0: a stack called from a Tick and no Reset is
	// the tick's, the rest setup's, as frame -1.)
	bool* firstTick = calloc((size_t)nsites, sizeof(*firstTick));
	for (int i = 0; i < nsites; i++) {
		int n = 0, shift = 0;
		for (;;) {
			uint8_t b = d[p++];
			n |= (b & 0x7F) << shift;
			shift += 7;
			if (!(b & 0x80))
				break;
		}
		char name[512];
		memcpy(name, d + p, (size_t)n < sizeof(name) - 1 ? (size_t)n : sizeof(name) - 1);
		name[n < (int)sizeof(name) - 1 ? n : (int)sizeof(name) - 1] = 0;
		p += (size_t)n;
		const char* callers = strstr(name, " < ");
		firstTick[i] = callers && strstr(callers, ".Tick") && !strstr(callers, "Reset") && !strstr(callers, "RegainFocus");
		siteQueue[i] = queueFor(siteKey(name), true);
	}
	// Second pass: count, then fill.
	for (size_t q = 8; q < recordsEnd; q += 12)
		siteQueue[*(int32_t*)(d + q + 4)]->count++;
	for (int i = 0; i < gQueueCount; i++) {
		gQueues[i].values = malloc(sizeof(uint32_t) * (size_t)(gQueues[i].count + 1));
		gQueues[i].frames = malloc(sizeof(int) * (size_t)(gQueues[i].count + 1));
		gQueues[i].count = 0;
	}
	for (size_t q = 8; q < recordsEnd; q += 12) {
		SiteQueue* sq = siteQueue[*(int32_t*)(d + q + 4)];
		int frame = *(int32_t*)(d + q);
		sq->frames[sq->count] = frame == 0 && !firstTick[*(int32_t*)(d + q + 4)] ? -1 : frame;
		sq->values[sq->count++] = *(uint32_t*)(d + q + 8);
	}
	// The draws the recording doesn't see (MersenneTwister.Next() isn't traced): the generator, run from the
	// recording's seed (SCNSEED, 3 by default) alongside its draws, has them between the recorded ones.
	{
		const char* seedEnv = getenv("SCNSEED");
		Random mt;
		randomSeed(&mt, seedEnv ? atoi(seedEnv) : 3);
		size_t n = (recordsEnd - 8) / 12, cap = 64;
		gHidden = malloc(sizeof(uint32_t) * cap);
		gHiddenFrames = malloc(sizeof(int) * cap);
		gHiddenFirstFrames = malloc(sizeof(int) * cap);
		gHiddenValid = true;
		int lastFrame = 0;
		for (size_t q = 8; q < recordsEnd && gHiddenValid; q += 12) {
			uint32_t want = *(uint32_t*)(d + q + 8);
			int tries = 0;
			for (uint32_t v = randomU32(&mt); v != want; v = randomU32(&mt)) {
				if (++tries > 64) { // (another seed, or draws it can't account for)
					gHiddenValid = false;
					break;
				}
				if ((size_t)gHiddenCount == cap) {
					cap *= 2;
					gHidden = realloc(gHidden, sizeof(uint32_t) * cap);
					gHiddenFrames = realloc(gHiddenFrames, sizeof(int) * cap);
					gHiddenFirstFrames = realloc(gHiddenFirstFrames, sizeof(int) * cap);
				}
				gHidden[gHiddenCount] = v;
				gHiddenFirstFrames[gHiddenCount] = lastFrame;
				gHiddenFrames[gHiddenCount++] = *(int32_t*)(d + q);
			}
			lastFrame = *(int32_t*)(d + q);
		}
		(void)n;
	}
	free(siteQueue);
	free(firstTick);
	free(d);
}

// Scene.randomUnrecorded: the next of the game's unrecorded draws (in its order), which must be this frame's
static uint32_t replayUnrecorded(void* ctx, const char* site)
{
	(void)ctx;
	if (getenv("SCNSITEFRAME") && gFrame == atoi(getenv("SCNSITEFRAME")))
		fprintf(stderr, "    draw %s (unrecorded)\n", site);
	if (!gHiddenValid || gHiddenNext >= gHiddenCount || gFrame < gHiddenFirstFrames[gHiddenNext] ||
	    gFrame > gHiddenFrames[gHiddenNext]) {
		if (!gRandomError)
			printf("  frame %d: the port draws unrecorded at %s, the game has %s\n", gFrame, site,
			       !gHiddenValid ? "no reconstructed draws (seed?)" : gHiddenNext >= gHiddenCount ? "no more" : "none this frame");
		gRandomError = true;
		return 0;
	}
	return gHidden[gHiddenNext++];
}

// (a gdb breakpoint: with SCNSITEFRAME, SCNSITEBT=<site prefix> calls it at each such draw that frame)
__attribute__((noinline)) void scnSiteBreak(const char* site) { __asm__ volatile("" ::"r"(site)); }

static uint32_t replayRandom(void* ctx, const char* site)
{
	(void)ctx;
	// SCNSITEFRAME=<frame>: every draw the port makes that frame, in order.
	if (getenv("SCNSITEFRAME") && gFrame == atoi(getenv("SCNSITEFRAME"))) {
		fprintf(stderr, "    draw %s\n", site);
		const char* bt = getenv("SCNSITEBT");
		if (bt && !strncmp(site, bt, strlen(bt)))
			scnSiteBreak(site);
	}
	// "<site>|<caller>": the port says which caller this call came from (the one to take when the game's JIT
	// inlined it there and two such callers draw the same frame)
	char siteBuf[128];
	const char* hint = strchr(site, '|');
	if (hint) {
		snprintf(siteBuf, sizeof(siteBuf), "%.*s", (int)(hint - site), site);
		site = siteBuf;
		hint++;
	}
	// SCNDRAWF=<frame>: each of the port's draws that frame, by site
	if (getenv("SCNDRAWF") && atoi(getenv("SCNDRAWF")) == gFrame)
		printf("  port draw f%d %s%s%s\n", gFrame, site, hint ? " | " : "", hint ? hint : "");
	site = particleKey(site);
	SiteQueue* q = queueFor(site, false);
	q = q ? q : queueFor(site, true);
	// (During the setup only the recording's setup draws are taken; past them the values don't matter.)
	if (gInSetup) {
		if (q->next < q->count && q->frames[q->next] < 0)
			return q->values[q->next++];
		static uint32_t lcg = 12345;
		lcg = lcg * 1664525u + 1013904223u;
		return lcg;
	}
	// Methods the game's JIT inlined into their callers late in the run: when the game has no draw at the
	// port's site this frame but has one at the caller's, it's that.
	static const struct { const char* site, *caller; } kInlinedCallers[] = {
		{ "Enemy.CheckSpawnEnemyPickup", "Enemy.AnimationMessageReceived" }, // (survival's crystal shard drop)
		{ "Triceraton.Reset", "TriceratonEnforcer.Reset" },
		{ "Enemy.Reset", "Boss.Reset" },
		{ "Enemy.Reset", "EnemySpawn.Reset" },
		{ "Enemy.StopAttack", "EnemySpawn.StopAttack" },
		{ "Enemy.StopAttack", "ParadoxShredder.BaseStateComboAttack" }, // (his combo's hits left)
		{ "ParadoxShredder.SelectLethalRiftProjectileVariantIndex", "ParadoxShredder.SpawnBurstAttack" },
		{ "FX.Reset", "SurvivalManager.ActivateWaveMembers" }, // (a wave's own effects reset as it starts)
		{ "Triceraton.Reset", "SurvivalManager.ActivateWaveMembers" },
		{ "Triceraton.Reset", "CameraBlockTrigger.InternalStartWave" },
		{ "PlayerMutation.SetupCurrentAttack", "Player.StateMutationAttack" },
		{ "Enemy.StopAttack", "Buzzer.StateAttackDefault" },
		{ "Tenderizer.ShootProjectileAttack", "Tenderizer.PassengerAnimationMessageReceived" }, // (dynamite, no target)
		{ "Enemy.StopAttack", "Tenderizer.StateDynamite" },
		{ "Enemy.StopAttack", "StatueOfTyranny.StatePoundWave" },
		{ "Enemy.StopAttack", "StatueOfTyranny.StateTiaraLaser" },
		{ "Enemy.StopAttack", "StatueOfTyranny.StateBallisticScream" },
		{ "Enemy.StopAttack", "StatueOfTyranny.StateMaraPalms" },
		{ "Enemy.StopAttack", "Tenderizer.StateStandardAttack" },
		{ "Enemy.StopAttack", "Tenderizer.StateMachineGun" },
		{ "Enemy.StopAttack", "Tenderizer.StateOutOfControl" },
		{ "Enemy.StopAttack", "Tenderizer.StateRollOver" },
		{ "Enemy.StopAttack", "FootWhip.StateWhipAttack" },
		{ "Enemy.StopAttack", "Groundchuck.StateRocketHorn" },
		{ "Enemy.StopAttack", "Groundchuck.StateCharge" },
		{ "Enemy.StopAttack", "Leatherhead.StateTailSlap" },
		{ "Enemy.StopAttack", "Leatherhead.StateBigBiteAttack" },
		{ "Enemy.StopAttack", "MouserModel3.StateGrabAntic" },
		{ "Enemy.StopAttack", "Metalhead.StateExtendedPunch" },
		{ "Enemy.StopAttack", "Metalhead.StateMissileRain" },
		{ "Enemy.StopAttack", "Metalhead.StateStandardAttack" },
		{ "Enemy.StopAttack", "Triceraton.StateCharge" },
		{ "Enemy.StopAttack", "Triceraton.StateRunInCharge" },
		{ "Enemy.StopAttack", "Triceraton.StateShoot" },
		{ "Enemy.StopAttack", "Triceraton.StatePokeAttack" },
		{ "Enemy.StopAttack", "FootKatana.StateJumpStabLanding" },
		{ "Enemy.StopAttack", "FootKatana.StateMoveToJump" },
		{ "Enemy.StopAttack", "FootKatana.StateJumpStab" },
		{ "Enemy.StopAttack", "Zorax.StateLaserBlastShoot" },
		{ "Enemy.StopAttack", "Zorax.StatePokeAttack" },
		{ "Enemy.StopAttack", "Baxter.StateShoot" },
		{ "Enemy.StopAttack", "Baxter.StateStandardAttack" },
		{ "Enemy.StopAttack", "StoneWarrior.StateCharge" },
		{ "Enemy.StopAttack", "GeneralTraag.StateShoot" },
		{ "Enemy.StopAttack", "FootDynamite.StateBombThrowAttack" },
		{ "StoneWarrior.Reset", "CameraBlockTrigger.StateActive" },
		{ "Enemy.StopAttack", "ChromeDome.StateRoaming" },
		{ "Enemy.StopAttack", "ChromeDome.StateFirstPersonAttack" },
		{ "Enemy.StopAttack", "PizzaMonster.StateStretchedMeleeAttack" },
		{ "Enemy.StopAttack", "StoneWarriorGrenadier.StateGrenadeThrowAttack" },
		{ "Enemy.StopAttack", "Slash.StateGrabAntic" },
		{ "Enemy.StopAttack", "Slash.StateShellDefense" },
		{ "Enemy.StopAttack", "Slash.StateThrowRock" },
		{ "Enemy.StopAttack", "Slash.StateStandardAttack" },
		{ "Enemy.StopAttack", "Bebop.StateLaserFrenzy" }, // (survival's Bebop: a frenzy into another)
		{ "Enemy.StopAttack", "Krang.StateRocketPunch" },
		{ "Enemy.StopAttack", "KrangTorso.StateTornado" },
		{ "Enemy.StopAttack", "Krang.StateStandardAttack" },
		{ "Enemy.StopAttack", "Shredder.BaseStateSlashAttack" },
		{ "Enemy.StopAttack", "Shredder.BaseStateSavateAttack" },
		{ "Enemy.StopAttack", "Shredder.StateThunderAttack" },
		{ "Enemy.StopAttack", "Shredder.StateSlashAttack2" },
		{ "Enemy.StopAttack", "Shredder.StateSlashAttack3" },
		{ "Enemy.StopAttack", "Shredder.StateStandardAttack" },
		{ "Enemy.StopAttack", "SuperShredder.StateGrabAntic" },
		{ "Enemy.StopAttack", "Bebop.StateBlast" },
		{ "Enemy.StopAttack", "BossHenchman.StateCharge" },
		{ "Enemy.StopAttack", "Dirtbag.StateDigAttack" },
		{ "Enemy.StopAttack", "Dirtbag.StateBlindingFlash" },
		{ "Enemy.StopAttack", "BossHenchman.StateStandardAttack" },
		{ "Enemy.StopAttack", "Wingnut.StateStandardAttack" },
		{ "Enemy.StopAttack", "FootWhip.StateWhipGrab" },
		{ "Enemy.StopAttack", "RoadkillRodneyTurbo.StateGrenadeDrop" },
		{ "Enemy.StopAttack", "FootKunai.StopAttack" },
		{ "FootJetpack.StartIdleMovement", "Enemy.StateIdle" },
		{ "FootJetpack.StartIdleMovement", "EnemySpawn.StateRoaming" },
		{ "FootJetpack.StartIdleMovement", "EnemySpawn.StatePending" },
		// (FootJetpack.StateSeeking's constructor inlined into FSM.ChangeState, from its idle: the game's stack there
		// reads as the generic "FSM.ChangeState" one, Enemy.StopAttack's)
		{ "FootJetpack.StateSeeking", "Enemy.StopAttack" },
		{ "FX.Reset", "CameraBlockTrigger.InternalStartWave" },
		{ "FX.Reset", "GameObjectPoolManager.SpawnObject" },
		{ "Helpers.Shuffle", "Boss.UpdateSummons" }, // (its summons' shuffle, once inlined)
		{ "StoneWarrior.Reset", "CameraBlockTrigger.StateActivating" }, // (a wave's warriors reset, inlined late)
		// (the stampede's waves, inlined late into each pattern's update)
		{ "RatKing.SpawnPiedPiperRatsAtPos", "RatKing.UpdatePiedPiperStampedeCurve" },
		{ "RatKing.SpawnPiedPiperRatsAtPos", "RatKing.UpdatePiedPiperStampedeBands" },
		{ "RatKing.SpawnPiedPiperRatsAtPos", "RatKing.UpdatePiedPiperStampedeBlocks" },
	};
	if (hint && (q->next >= q->count || q->frames[q->next] != gFrame)) {
		SiteQueue* c = queueFor(hint, false);
		if (c && c->next < c->count && c->frames[c->next] == gFrame) {
			q->used = true;
			q = c;
		}
	}
	if (q->next >= q->count || q->frames[q->next] != gFrame)
		for (unsigned i = 0; i < sizeof(kInlinedCallers) / sizeof(kInlinedCallers[0]); i++) {
			SiteQueue* c = strcmp(site, kInlinedCallers[i].site) ? NULL : queueFor(kInlinedCallers[i].caller, false);
			if (c && c->next < c->count && c->frames[c->next] == gFrame) {
				q->used = true;
				q = c;
				break;
			}
		}
	q->used = true;
	if (q->next >= q->count) {
		if (!gRandomError)
			printf("  frame %d: the port draws at %s, the game has no more draws there\n", gFrame, site);
		gRandomError = true;
		return 0;
	}
	return q->values[q->next++];
}

static void beginFrameDraws(void)
{
	for (int i = 0; i < gQueueCount; i++)
		gQueues[i].portThisFrame = gQueues[i].next;
}

// Every ported call site must have drawn exactly as often as the game's this frame; the draws of call
// sites the port doesn't have are skipped.
// While the intro cutscene drives the player (not ported), its animations' effects aren't the port's.
static bool gInCutscene;

static bool checkDrawCounts(int frame)
{
	bool ok = true;
	for (int i = 0; i < gQueueCount; i++) {
		SiteQueue* q = &gQueues[i];
		int start = q->portThisFrame;
		int game = 0;
		while (start + game < q->count && q->frames[start + game] == frame)
			game++;
		int port = q->next - start;
		if (getenv("SCNSITEFRAME") && frame == atoi(getenv("SCNSITEFRAME")) && game > 0) // (and the game's, per site)
			fprintf(stderr, "    game %s x%d\n", q->key, game);
		// (Player.HandleDeflect: its AudioManager.PlaySound, inlined into it late in the run, draws there too when the
		// deflect sound picks one of several; the port's test runs have no sounds: each deflect's second draw skipped)
		bool deflectSound = !strcmp(q->key, "Player.HandleDeflect") && port > 0 && game > port && game <= 2 * port;
		if (q->used && game != port && !deflectSound && !(gInCutscene && !strcmp(q->key, "FX.Reset"))) {
			printf("  frame %d: %s drew %d time(s) in the game, %d in the port\n", frame, q->key, game, port);
			ok = false;
		}
		if (!q->used || port < game)
			q->next = start + game;
	}
	return ok;
}

// Skips the game's draws before a frame (its setup resets, which the port also makes, from its own
// generator, since their values never matter).
static void skipDrawsBefore(int frame)
{
	for (int i = 0; i < gQueueCount; i++)
		while (gQueues[i].next < gQueues[i].count && gQueues[i].frames[gQueues[i].next] < frame)
			gQueues[i].next++;
}

// ---- Trace ----

enum { H_AX, H_AY, H_DX, H_DY, H_APX, H_APY, H_DPX, H_DPY, H_HELD, H_PRESSED, H_CAMX, H_CAMY, H_PATH, H_CAMBLOCK, H_CUTSCENE,
       H_FREEZE, H_DRAWS, H_COUNT };
enum { C_ID, C_ACTIVE, C_X, C_Y, C_Z, C_SX, C_SY, C_SZ, C_MX, C_MY, C_MZ, C_AX, C_AY, C_AZ, C_STATE, C_SPAWN, C_ANIM, C_FRAME,
       C_FLIP, C_HP, C_ATTACK, C_PAUSED, C_FROZEN, C_BODY, C_MASK, C_TIMER, C_TARGET, C_SLOT, C_VISIBLE, C_DELAY, C_INDEX,
       C_COUNT };
static const char* kCharColumns[C_COUNT] = { "id", "active", "x", "y", "z", "speedX", "speedY", "speedZ", "maxX", "maxY", "maxZ",
	"accX", "accY", "accZ", "state", "spawnState", "anim", "frame", "flip", "hp", "attackState", "paused", "frozen",
	"body", "mask", "localTimer", "target", "slot", "visible", "delay", "index" };

typedef struct {
	const float* in;       // (every player's input, P1 first: H_AX..H_PRESSED each)
	const float* head;     // (H_AX..H_PRESSED: the last player's input; H_CAMX on: the camera and the rest)
	int          nblocks;
	const float* blocks;   // 4 per block
	int          nwave;
	const float* wave;     // 3 per wave object
	int          nchars;
	const float* chars;    // C_COUNT per character
	int          nextra;   // (a survival run's: the manager's state, the run's counts, the fade, the wave draws)
	const float* extra;
} Row;

typedef struct {
	int     players;   // (v4: the co-op run's; v3: one)
	int     frames;
	Row*    rows;
	char**  types;
	int     ntypes;
} Trace;

static void loadTrace(const char* path, Trace* t)
{
	size_t size;
	uint8_t* d = readAll(path, &size);
	// (v4: a co-op run, its player count after the spawn, each row's input every player's)
	int version = ((int32_t*)d)[1];
	if (((uint32_t*)d)[0] != 0x4E435354u || (version != 3 && version != 4)) {
		fprintf(stderr, "%s: not a TSCN v3 or v4 trace\n", path);
		exit(2);
	}
	size_t p = 8 + 12;
	t->players = 1;
	if (version == 4) {
		t->players = *(int32_t*)(d + p);
		p += 4;
		if (t->players < 1 || t->players > SCENE_MAX_PLAYERS) {
			fprintf(stderr, "%s: %d players\n", path, t->players);
			exit(2);
		}
	}
	int extraIn = (t->players - 1) * H_CAMX; // (the other players' inputs before the camera)
	t->frames = *(int32_t*)(d + p);
	p += 4;
	t->rows = calloc((size_t)t->frames, sizeof(Row));
	for (int f = 0; f < t->frames; f++) {
		int n = *(int32_t*)(d + p);
		p += 4;
		const float* r = (const float*)(d + p);
		p += (size_t)n * 4;
		Row* row = &t->rows[f];
		row->in = r;
		row->head = r + extraIn;
		int k = extraIn + H_COUNT;
		row->nblocks = (int)r[k++];
		row->blocks = r + k;
		k += row->nblocks * 4;
		row->nwave = (int)r[k++];
		row->wave = r + k;
		k += row->nwave * 3;
		row->nchars = (int)r[k++];
		row->chars = r + k;
		k += row->nchars * C_COUNT;
		row->nextra = k < n ? (int)r[k] : 0;
		row->extra = k < n ? r + k + 1 : NULL;
	}
	t->ntypes = *(int32_t*)(d + p);
	p += 4;
	t->types = calloc((size_t)t->ntypes, sizeof(char*));
	for (int i = 0; i < t->ntypes; i++) {
		int n = 0, shift = 0;
		for (;;) {
			uint8_t b = d[p++];
			n |= (b & 0x7F) << shift;
			shift += 7;
			if (!(b & 0x80))
				break;
		}
		t->types[i] = malloc((size_t)n + 1);
		memcpy(t->types[i], d + p, (size_t)n);
		t->types[i][n] = 0;
		p += (size_t)n;
	}
}

// ---- Stage ----

static void loadStage(const char* path, CollisionMap* map, const float** camPath, int* pathCount, float* camX, float* camY)
{
	size_t size;
	uint8_t* stg = readAll(path, &size);
	static uint8_t* lastStg; // (a survival dimension's before: not the state's any more, as on the 3DS)
	if (lastStg)
		snapAssetForget(lastStg);
	lastStg = stg;
	snapAsset(path, stg, size); // (the camera's path and the playfield's map point into it)
	const TstgHeader* h = (const TstgHeader*)stg;
	if (h->magic != TSTG_MAGIC || h->version != TSTG_VERSION) {
		fprintf(stderr, "%s: not a v%d stage\n", path, TSTG_VERSION);
		exit(2);
	}
	const uint8_t* p = stg + sizeof(*h);
	p += tstgSheetTables(h) + h->priorityCount * sizeof(TstgPriority) + h->animSetCount * 4;
	p += h->imageCount * sizeof(TstgImage) + h->pieceCount * sizeof(TanmPiece);
	p += h->spriteCount * sizeof(TstgSprite) + h->animCount * sizeof(TstgAnim);
	const TstgObject* objects = (const TstgObject*)p;
	p += h->objectCount * sizeof(TstgObject);
	p = physicsReadMap(map, h->hmWidth, h->hmHeight, h->hmTileSize, p);
	*camPath = (const float*)p;
	*pathCount = h->pathCount;
	const char* strings = (const char*)(p + h->pathCount * 8);
	*camX = *camY = 0;
	for (uint32_t i = 0; i < h->objectCount; i++) {
		if (!strcmp(strings + objects[i].type, "BeatEmUpCamera")) {
			*camX = objects[i].x;
			*camY = objects[i].y;
		}
	}
}

typedef struct {
	char    path[128];
	AnimSet set;
} LoadedSet;

static LoadedSet gSets[256];
static int gSetCount;

static const AnimSet* loadSet(const char* romfs, const char* rel)
{
	for (int i = 0; i < gSetCount; i++)
		if (!strcmp(gSets[i].path, rel))
			return &gSets[i].set;
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", romfs, rel);
	size_t size;
	void* blob = readAll(path, &size);
	if (gSetCount >= 256) {
		fprintf(stderr, "too many animation sets\n");
		exit(2);
	}
	LoadedSet* l = &gSets[gSetCount++];
	snprintf(l->path, sizeof(l->path), "%s", rel);
	if (!animDataParse(&l->set, blob, size)) {
		fprintf(stderr, "%s: bad animation set\n", path);
		exit(2);
	}
	char key[160];
	snprintf(key, sizeof(key), "set %s", rel);
	snapAsset(key, &l->set, sizeof(l->set));
	snprintf(key, sizeof(key), "file %s", rel);
	snapAsset(key, blob, size);
	return &l->set;
}

// ---- Main ----

// Stage.Init's rooms: each scene with its own camera and playfield (one for most stages). The current room's are
// sc, cm, co and mp in main.
#define MAX_ROOMS 4
static Scene        gScenes[MAX_ROOMS];
static StageCamera  gCams[MAX_ROOMS];
static CameraObject gCamObjs[MAX_ROOMS];
static CollisionMap gMaps[MAX_ROOMS];
static int          gRoomCount, gRoomFirst[MAX_ROOMS], gRoomObjects[MAX_ROOMS];

// A player's number from a knob of one number a player, comma separated (P1 first, as the oracle reads it): 0 if none.
static int playerKnob(const char* name, int player)
{
	const char* v = getenv(name);
	for (int k = 0; v && k < player; k++) {
		v = strchr(v, ',');
		if (v)
			v++;
	}
	return v ? atoi(v) : 0;
}

// The players (P1 first: the command line's character, then SCNCOOP's, as the oracle's co-op run joined them), each
// brought in by the scene's spawner (Scene2d.SpawnPlayer by its PlayerID), with its info carried from room to room
// (each room spawns its own player).
typedef struct {
	Player               p;
	bool                 added;     // (in the scene: Scene2d._players has it)
	const TchrCharacter* chr;
	const AnimSet*       set;
	bool                 carrying;
	PlayerCarry          carry;
	char                 tag[64];   // (the trace's "|POOLED_<character>_")
	int                  traceIndex; // (its scene list index in the trace, from when it's there)
	bool                 livesSet;
} StagePlayer;
static StagePlayer gPlayers[SCENE_MAX_PLAYERS];
static int gPlayerTotal = 1;
// (P1: the survival and How To Play runs' one player)
#define gPlayer gPlayers[0].p
#define gPlayerAdded gPlayers[0].added
#define gChr gPlayers[0].chr
#define gPlayerSet gPlayers[0].set
#define gCarrying gPlayers[0].carrying
#define gCarry gPlayers[0].carry
static const TchrHeader* gChars;

// (which of our players the trace's "<class>|POOLED_<character>_<n>" is: -1 for none)
static int playerForType(const char* type)
{
	for (int i = 0; i < gPlayerTotal; i++)
		if (gPlayers[i].tag[0] && strstr(type, gPlayers[i].tag))
			return i;
	return -1;
}
static const AttackList* gAttacks;
static const uint8_t* gLvl;
static const char* gRomfs;
static const AttackList* gGrowAttacks;
static ParticleLibrary* gGrowParticles;

// GameObjectPoolManager.AddPoolInternal for a pool that's run out: new copies of its first object, named on from
// the pool's last (POOLED_<name>_<index>). (Projectiles, effects and particle effects: the pools seen running out.)
static int growPoolIn(Scene* s, int pool, SceneObject** out, int count);

static int byObject(const void* a, const void* b)
{
	uintptr_t x = (uintptr_t)*(SceneObject* const*)a, y = (uintptr_t)*(SceneObject* const*)b;
	return x < y ? -1 : x > y;
}

// (a survival dimension switch: what the 3DS's levelFree frees of the level's objects and its pools' grown ones, freed
// here too: their hit lists, bosses' parts, emitters, cutscene players' own; the objects' blocks are forgotten with the
// load's tag)
static void levelObjectsFree(Scene* s)
{
	int n = s->levelCount;
	for (int i = 0; i < s->poolCount; i++)
		n += s->pools[i].count;
	SceneObject** all = malloc((size_t)(n ? n : 1) * sizeof(SceneObject*));
	int k = 0;
	for (int i = 0; i < s->levelCount; i++)
		if (s->level[i])
			all[k++] = s->level[i];
	for (int i = 0; i < s->poolCount; i++)
		for (int j = 0; j < s->pools[i].count; j++)
			all[k++] = s->pools[i].objects[j];
	qsort(all, (size_t)k, sizeof(all[0]), byObject);
	for (int i = 0; i < k; i++) {
		SceneObject* o = all[i];
		if (i > 0 && all[i - 1] == o)
			continue;
		if (o->kind == OBJ_ENEMY) {
			SNAP_FREE(((Enemy*)o)->c.hits);
			((Enemy*)o)->c.hits = NULL;
			enemyFreeBoss((Enemy*)o);
		} else if (o->kind == OBJ_PROJECTILE) {
			SNAP_FREE(((Projectile*)o)->c.hits);
			((Projectile*)o)->c.hits = NULL;
			projectileFree((Projectile*)o);
		} else if (o->kind == OBJ_BREAKABLE) {
			SNAP_FREE(((Breakable*)o)->c.hits);
			((Breakable*)o)->c.hits = NULL;
		} else if (o->kind == OBJ_PARTICLEFX) {
			particleFXFree((ParticleFX*)o);
		} else if (o->kind == OBJ_CUTSCENE) {
			cutscenePlayerFree((CutscenePlayer*)o);
		}
	}
	free(all);
}
static int growPool(Scene* s, int pool, SceneObject** out, int count, void* ctx)
{
	(void)ctx;
	uint8_t was = snapSetTag(1); // (the level's, as the load's: forgotten at a survival dimension switch)
	int made = growPoolIn(s, pool, out, count);
	snapSetTag(was);
	return made;
}

static int growPoolIn(Scene* s, int pool, SceneObject** out, int count)
{
	const LvlHeader* lh = (const LvlHeader*)gLvl;
	const LvlPool* pd = (const LvlPool*)(gLvl + lh->poolsOffset) + pool;
	const LvlObject* t = (const LvlObject*)(gLvl + lh->objectsOffset) + pd->firstObject;
	if (t->kind != LVL_OBJ_PROJECTILE && t->kind != LVL_OBJ_FX && t->kind != LVL_OBJ_PARTICLEFX && t->kind != LVL_OBJ_ENEMY)
		return 0;
	size_t base = strlen(t->name);
	const char* us = strrchr(t->name, '_');
	if (us)
		base = (size_t)(us - t->name);
	int made = 0;
	for (; made < count; made++) {
		SceneObject* o = NULL;
		char* name = SNAP_CALLOC(base + 8, char);
		if (t->kind == LVL_OBJ_PROJECTILE) {
			const LvlProjectile* data = (const LvlProjectile*)(gLvl + lh->projectilesOffset) + t->data;
			Projectile* p = SNAP_CALLOC(1, Projectile);
			if (p && name) {
				projectileInit(p, data, t, loadSet(gRomfs, data->animSet), gGrowAttacks, gGrowParticles, s);
				o = &p->c.obj;
			} else {
				SNAP_FREE(p);
			}
		} else if (t->kind == LVL_OBJ_ENEMY) { // (co-op: more spawned than one player's pool has, Mother Mouser's mousers)
			const LvlEnemy* data = (const LvlEnemy*)(gLvl + lh->enemiesOffset) + t->data;
			Enemy* en = SNAP_CALLOC(1, Enemy);
			if (en && name) {
				enemyInit(en, data, t, loadSet(gRomfs, data->e.animSet),
				          data->e.equipmentAnimSet[0] ? loadSet(gRomfs, data->e.equipmentAnimSet) : NULL,
				          (const LvlEquipPair*)(gLvl + lh->equipPairsOffset), gGrowAttacks, s);
				if (data->e.shieldAnimSet[0])
					enemyInitShield(en, loadSet(gRomfs, data->e.shieldAnimSet));
				if (data->e.boss >= 0 && (uint32_t)data->e.boss < lh->bossCount) {
					const LvlBoss* bd = (const LvlBoss*)(gLvl + lh->bossesOffset) + data->e.boss;
					const char* overlay = bd->blastFXAnimSet[0] ? bd->blastFXAnimSet : bd->bxShieldAnimSet[0] ? bd->bxShieldAnimSet : bd->stSpecialFXAnimSet[0] ? bd->stSpecialFXAnimSet : bd->cdPOVAnimSet;
					enemyInitBoss(en, bd, overlay[0] ? loadSet(gRomfs, overlay) : NULL, gGrowAttacks);
				}
				o = &en->c.obj;
			} else {
				SNAP_FREE(en);
			}
		} else if (t->kind == LVL_OBJ_FX) {
			const LvlFX* data = (const LvlFX*)(gLvl + lh->fxOffset) + t->data;
			FX* fx = SNAP_CALLOC(1, FX);
			if (fx && name) {
				fxInit(fx, data, t, loadSet(gRomfs, data->animSet), s);
				o = &fx->obj;
			} else {
				SNAP_FREE(fx);
			}
		} else {
			const LvlParticleFX* data = (const LvlParticleFX*)(gLvl + lh->particleFXOffset) + t->data;
			ParticleFX* pfx = SNAP_CALLOC(1, ParticleFX);
			if (pfx && name) {
				particleFXInit(pfx, data, t, gGrowParticles, s);
				o = &pfx->obj;
			} else {
				SNAP_FREE(pfx);
			}
		}
		if (!o) {
			SNAP_FREE(name);
			break;
		}
		snprintf(name, base + 8, "%.*s_%03d", (int)base, t->name, s->pools[pool].count + made);
		o->name = name;
		out[made] = o;
	}
	return made;
}

// The stage's rooms going from one to the next (the players' infos carried over: StagePlayer).
static StageRooms  gStage;

static void onRoomExit(Scene* s, const LvlRoomExit* exit, void* ctx)
{
	(void)ctx;
	stageRoomsOnRoomExit(&gStage, s, exit);
}

static bool spawnPlayer(Scene* s, int id, Vec3 pos, bool forced, void* ctx)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerTotal || gPlayers[id].added)
		return false;
	StagePlayer* sp = &gPlayers[id];
	Player* p = &sp->p;
	if (gSurvival && sp->carrying && sp->carry.lifeCount <= 0) // (GamePlayerInfo.CanCurrentlySpawn: lives left)
		return false;
	if (sp->carrying && sp->carry.keepsPushback) // (the same pooled object: its factor as it is now, SetActiveModifier's)
		sp->carry.pushbackSpeedFactor = p->c.pbSpeedFactor;
	const LvlHeader* lh = (const LvlHeader*)gLvl;
	playerInit(p, sp->chr, &gChars->settings, sp->set, gAttacks, s, NULL, NULL);
	p->playerId = id;
	const LvlPlayerClass* classes = (const LvlPlayerClass*)(gLvl + lh->playerClassesOffset);
	for (uint32_t k = 0; k < lh->playerClassCount; k++)
		if (!strcmp(classes[k].name, sp->chr->name))
			playerSetClass(p, &classes[k]);
	// (SCNSTORY: the hero's power level SCNPL and score SCNSCORE, as the player's own save in the oracle had them)
	if (s->story)
		playerSetStoryProgress(p, playerKnob("SCNPL", id), playerKnob("SCNSCORE", id));
	// (survival's start: the hero's crystals' bonuses, SCNCRYSTALS as the oracle's save had them: a fresh save's none)
	// (co-op: each player's own save, SCNCRYSTALS<n> for player n from 2 on, as the oracle's)
	char crystalsKnob[24];
	snprintf(crystalsKnob, sizeof(crystalsKnob), id == 0 ? "SCNCRYSTALS" : "SCNCRYSTALS%d", id + 1);
	if (gSurvival && !sp->carrying)
		playerSetSurvivalStats(p, gSurvival->data, getenv(crystalsKnob) ? atoi(getenv(crystalsKnob)) : 0,
		                       gSurvival->info->kidsMode);
	if (sp->carrying)
		playerApplyCarry(p, &sp->carry);
	playerLinkMessages(p);
	playerSpawn(p, pos.x, pos.y, pos.z, forced);
	if (gSurvival)
		p->c.obj.pooled = true; // (survival: POOLED_<character>_000, despawned between arenas)
	sp->added = true;
	return true;
}

// How To Play (a level with sequences): the players its sequences spawn, one per character (HowToPlaySequence.SpawnPlayer:
// Scene2d.SpawnPlayer of the character's pool, POOLED_<character>_000), each on its sequence's scripted controller.
#define HTP_MAX_CHARS 8
typedef struct {
	const TchrCharacter* chr;
	Player               p;
	bool                 spawned; // (ever)
	bool                 inScene;
} HtpChar;
static HtpChar   gHtpChars[HTP_MAX_CHARS];
static PlainCamera gHtpCamera; // (its scene's GameCamera2d)
static int       gHtpCharCount;
static HowToPlay gHtp;

static void htpRefresh(void* ctx) { howToPlayRefreshInput(ctx); }

static Player* htpSpawnPlayer(void* ctx, const char* character, Vec3 pos, HtpController* controller)
{
	Scene* s = ctx;
	const TchrCharacter* chr = NULL;
	for (int i = 0; i < gChars->count; i++)
		if (!strcmp(((const TchrCharacter*)(gChars + 1))[i].name, character))
			chr = &((const TchrCharacter*)(gChars + 1))[i];
	if (!chr)
		return NULL;
	HtpChar* hc = NULL;
	for (int i = 0; i < gHtpCharCount && !hc; i++)
		if (gHtpChars[i].chr == chr)
			hc = &gHtpChars[i];
	if (!hc) {
		if (gHtpCharCount >= HTP_MAX_CHARS)
			return NULL;
		hc = &gHtpChars[gHtpCharCount++];
		hc->chr = chr;
	}
	Player* p = &hc->p;
	// (the pool's object: in the scene's list at its end, reset, where it spawns; then SpawnIn)
	const LvlHeader* lh = (const LvlHeader*)gLvl;
	playerInit(p, chr, &gChars->settings, loadSet(gRomfs, chr->animSet), gAttacks, s, NULL, NULL);
	p->c.obj.pooled = true;
	const LvlPlayerClass* classes = (const LvlPlayerClass*)(gLvl + lh->playerClassesOffset);
	for (uint32_t k = 0; k < lh->playerClassCount; k++)
		if (!strcmp(classes[k].name, chr->name))
			playerSetClass(p, &classes[k]);
	playerLinkMessages(p);
	playerSetInput(p, &controller->input);
	p->inputRefresh = htpRefresh;
	p->inputRefreshCtx = controller;
	// (story mode: its hero's power level and score in the save, SCNPL and SCNSCORE as the oracle's save has them)
	if (s->story) {
		p->powerLevel = getenv("SCNPL") ? atoi(getenv("SCNPL")) : 0;
		p->score = getenv("SCNSCORE") ? atoi(getenv("SCNSCORE")) : 0;
	}
	p->c.obj.initialPos = pos;
	playerSpawn(p, pos.x, pos.y, pos.z, false);
	p->spawnDroppingIn = true; // (SpawnIn not at the start, not forced)
	sceneBroadcast(s, NULL, MSG_PLAYER_SPAWNED, p);
	hc->spawned = true;
	hc->inScene = true;
	return p;
}

// Scene2d.RemovePlayer: out (the pool takes it back at the playfield's PostTick)
static void htpDespawnPlayer(void* ctx, Player* p)
{
	for (int i = 0; i < gHtpCharCount; i++)
		if (&gHtpChars[i].p == p)
			gHtpChars[i].inScene = false;
	Scene* s = ctx;
	p->c.obj.active = false;
	sceneRemovePlayer(s, p);
	p->inputRefresh = NULL;
}

static void htpHudTick(Scene* s, float dt, void* ctx) { howToPlayHudTick(ctx, dt); }

// The trace's player "<class>|POOLED_<character>_<n>" as ours (NULL: not one of the How To Play's characters)
static HtpChar* htpCharFor(const char* bar)
{
	if (!bar || strncmp(bar + 1, "POOLED_", 7))
		return NULL;
	for (int i = 0; i < gChars->count; i++) {
		const TchrCharacter* chr = &((const TchrCharacter*)(gChars + 1))[i];
		size_t n = strlen(chr->name);
		if (!strncmp(bar + 8, chr->name, n) && bar[8 + n] == '_') {
			for (int k = 0; k < gHtpCharCount; k++)
				if (gHtpChars[k].chr == chr)
					return &gHtpChars[k];
			static HtpChar none;
			return &none;
		}
	}
	return NULL;
}

static const AnimSet* loadSetForCutscene(const char* path);
// (SCNACTIVE's sort: ordinal, as the oracle's)
static int cmpNames(const void* a, const void* b) { return strcmp(*(const char* const*)a, *(const char* const*)b); }

static const ObjectVT puppetVT = { 0 };
static const ObjectVT* livePlayerVT;

static bool isWaveObjectType(const char* type)
{
	return !strcmp(type, "CutscenePlayer") || !strcmp(type, "AnimatedSpawner") || !strcmp(type, "Breakable") ||
	       !strcmp(type, "Throwable");
}

static const char* stateName(const SceneObject* o, int state)
{
	return o->kind == OBJ_PLAYER ? playerStateName(state) : enemyStateName(state);
}

// Survival: the run (SurvivalInfo), the dimension's manager, ContextManager around it
static SurvivalInfo       gSurvInfo;
static Survival           gSurv;
static SurvivalContextRun gSurvRun;
static void survHudTick(Scene* s, float dt, void* ctx) { (void)s; survivalHudTick(ctx, dt); }
// GamePlayerInfo.Lives and HP of a player out of the scene: as it left it (its carry), or a player not in yet (its
// starting lives, full HP)
static bool survPlayerInfo(void* ctx, int id, int* lives, int* hp)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerTotal)
		return false;
	const StagePlayer* sp = &gPlayers[id];
	if (sp->added) {
		*lives = sp->p.lifeCount;
		*hp = sp->p.c.hp;
	} else if (sp->carrying) {
		*lives = sp->carry.lifeCount;
		*hp = sp->carry.hp;
	} else {
		*lives = gSurvival ? gSurvival->data->startingLifeCount : 1;
		*hp = 1;
	}
	return true;
}
static void survSetPlayerInfo(void* ctx, int id, int lives, int hp)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerTotal)
		return;
	StagePlayer* sp = &gPlayers[id];
	if (sp->added) {
		sp->p.lifeCount = lives;
		playerSetHP(&sp->p, hp);
	} else if (sp->carrying) {
		sp->carry.lifeCount = lives;
		sp->carry.hp = hp;
	}
}
static void survSwitch(void* ctx, int where, float duration) { (void)ctx; survivalContextSwitch(&gSurvRun, where, duration); }
// (Extra's columns, as TMNTExtract survival records them)
enum { X_STATE, X_WAVES, X_ARENAS, X_CRYSTALS, X_REQUIRED, X_LEVEL, X_MODIFIER, X_DIMENSION, X_FADE, X_LOADING, X_TIMER,
       X_WAVE_DRAWS, X_COUNT };
static const char* kExtraColumns[X_COUNT] = { "state", "waves", "arenas", "crystals", "required", "level", "modifier",
	"dimension", "fade", "loading", "timer", "waveDraws" };
static long gWaveDraws;
static int  gLastWaveMti = -1;

// A float as C#'s "R" writes it: the fewest digits that read back as the same float
static const char* fmtR(char* out, size_t size, float v)
{
	for (int prec = 1; prec <= 9; prec++) {
		snprintf(out, size, "%.*g", prec, (double)v);
		if (strtof(out, NULL) == v)
			break;
	}
	return out;
}

// The level complete info as it's made, and each player's stats then: the oracle's AwardProbe lines
static void printLevelCompleteInfo(const Scene* s)
{
	char t[32], winners[32] = "", kos[64] = "";
	for (int id = 0; id < SCENE_MAX_PLAYERS; id++) {
		if (s->levelCompleteStreakWinners & (1u << id))
			snprintf(winners + strlen(winners), sizeof(winners) - strlen(winners), "%s%d", winners[0] ? "," : "", id);
		if (s->levelCompleteKOs[id] != -1)
			snprintf(kos + strlen(kos), sizeof(kos) - strlen(kos), "%s%d:%d", kos[0] ? " " : "", id, s->levelCompleteKOs[id]);
	}
	printf("  f%d LEVELCOMPLETE award %d winner %d time %s hits %d streak %d winners %s kos %s\n", gFrame,
	       s->levelCompleteAward == AWARD_COUNT ? 11 : s->levelCompleteAward, s->levelCompleteAwardWinner,
	       fmtR(t, sizeof(t), s->levelCompleteTime), s->levelCompleteHits, s->levelCompleteStreak,
	       winners[0] ? winners : "-", kos);
	for (int i = 0; i < sceneSessionPlayers(s); i++) {
		int id = sceneSessionId(s, i);
		const Player* p = scenePlayerById(s, id);
		if (!p) {
			printf("  player %d: not in the scene\n", id);
			continue;
		}
		char a[32], b[32], c[32];
		printf("  player %d: defeated %d finalhit %d air %s sprint %s dodge 0 thrown %d damage %d pickups %d idle %s broken %d "
		       "score %d\n", id, p->enemiesDefeated, p->finalHitOnBoss ? 1 : 0, fmtR(a, sizeof(a), p->timeInAir),
		       fmtR(b, sizeof(b), p->timeSprinting), p->enemiesThrown, p->totalDamageTaken, p->totalPickupsCollected,
		       fmtR(c, sizeof(c), p->totalTimeIdle), p->totalDestroyedObjects, p->score);
	}
}

// ---- Snapshot ----

// (story mode: GameInfo.StartStage's challenges, their progress the stage's)
static Challenges gChallenges;

// (the arrays the loop reads, the snapshot turning them into the restored ones)
typedef struct {
	WaveProxy*  proxies;
	Enemy*      enemies;
	Breakable*  breakables;
} LoadedArrays;
static LoadedArrays gLoaded;

// The test's own state at the snapshot (the extra block): the frame, the room, the cameras' targets, the draw queues' places
typedef struct {
	int  frame, room, hiddenNext, queueCount;
	bool playerLive;
	bool cameraTargetedBy[SCENE_MAX_PLAYERS];
	// (survival: the dimension's level and stage the run's in, loaded before the state's taken in; the wave draws' count)
	bool survival;
	char lvl[256], stg[256];
	long waveDraws;
	int  lastWaveMti;
} HarnessState;
typedef struct {
	char key[96];
	int  next;
} QueuePlace;

static void snapRegisterTest(void)
{
	sceneSnapStatics();
	SNAP_STATIC(gScenes, Scene);
	SNAP_STATIC(gCams, StageCamera);
	SNAP_STATIC(gCamObjs, CameraObject);
	SNAP_STATIC(gMaps, CollisionMap);
	SNAP_STATIC(gStage, StageRooms);
	SNAP_STATIC(gPlayers, StagePlayer);
	SNAP_STATIC(gLoaded, LoadedArrays);
	SNAP_STATIC(gChallenges, Challenges);
	SNAP_STATIC(gSurvInfo, SurvivalInfo);
	SNAP_STATIC(gSurv, Survival);
	SNAP_STATIC(gSurvRun, SurvivalContextRun);
	SNAP_STATIC(gPlayerCanVote, bool);
	// (this program's image: pointers into it, code and constants, are the same in every run of it: linked without ASLR)
	extern char __ImageBase;
	const uint8_t* pe = (const uint8_t*)&__ImageBase;
	__asm__("" : "+r"(pe)); // (the whole image, not one char: no bounds warnings)
	uint32_t nt = *(const uint32_t*)(pe + 0x3C);
	uint32_t imageSize = *(const uint32_t*)(pe + nt + 24 + 56);
	snapSetImage((uintptr_t)pe, (uintptr_t)pe + imageSize);
}

// (SCNSNAPDUMP) the program's .data and .bss, as they are
static void snapDumpStatics(const char* path)
{
	extern char __ImageBase;
	const uint8_t* pe = (const uint8_t*)&__ImageBase;
	__asm__("" : "+r"(pe)); // (the whole image, not one char: no bounds warnings)
	uint32_t nt = *(const uint32_t*)(pe + 0x3C);
	uint16_t sections = *(const uint16_t*)(pe + nt + 6), optSize = *(const uint16_t*)(pe + nt + 20);
	const uint8_t* sh = pe + nt + 24 + optSize;
	FILE* f = fopen(path, "wb");
	if (!f)
		return;
	for (int i = 0; i < sections; i++, sh += 40) {
		if (strncmp((const char*)sh, ".data", 8) && strncmp((const char*)sh, ".bss", 8))
			continue;
		uint32_t size = *(const uint32_t*)(sh + 8), rva = *(const uint32_t*)(sh + 12);
		uint64_t at = (uint64_t)(uintptr_t)(pe + rva);
		fwrite(&at, 8, 1, f);
		fwrite(&size, 4, 1, f);
		fwrite(pe + rva, 1, size, f);
	}
	fclose(f);
}

static bool snapLoadAsset(void* ctx, const char* key)
{
	(void)ctx;
	if (!strncmp(key, "set ", 4)) { // (a set the run had loaded by then, a pool grown, a cutscene's)
		loadSet(gRomfs, key + 4);
		return true;
	}
	return false;
}

static void snapWrite(int frame, int room, bool playerLive, const bool* targeted, bool survival, const char* lvl,
                      const char* stg)
{
	size_t n = sizeof(HarnessState) + (size_t)gQueueCount * sizeof(QueuePlace);
	uint8_t* extra = calloc(1, n);
	HarnessState* h = (HarnessState*)extra;
	h->frame = frame;
	h->room = room;
	h->hiddenNext = gHiddenNext;
	h->queueCount = gQueueCount;
	h->playerLive = playerLive;
	memcpy(h->cameraTargetedBy, targeted, sizeof(h->cameraTargetedBy));
	h->survival = survival;
	snprintf(h->lvl, sizeof(h->lvl), "%s", lvl);
	snprintf(h->stg, sizeof(h->stg), "%s", stg);
	h->waveDraws = gWaveDraws;
	h->lastWaveMti = gLastWaveMti;
	QueuePlace* q = (QueuePlace*)(h + 1);
	for (int i = 0; i < gQueueCount; i++) {
		snprintf(q[i].key, sizeof(q[i].key), "%s", gQueues[i].key);
		q[i].next = gQueues[i].next;
	}
	const char* path = getenv("SCNSNAPFILE") ? getenv("SCNSNAPFILE") : "snapshot.bin";
	if (snapRegistrationError())
		printf("  snapshot: %s\n", snapRegistrationError());
	SnapStats st = snapStats();
	if (!snapWriteFile(path, extra, n)) {
		printf("snapshot at frame %d: can't write %s\n", frame, path);
		exit(1);
	}
	printf("snapshot at frame %d: %d statics %zu bytes, %d blocks %zu bytes, %d loaded %zu bytes\n", frame, st.statics,
	       st.staticBytes, st.heap, st.heapBytes, st.assets, st.assetBytes);
	if (getenv("SCNSNAPDUMP")) {
		char dump[512];
		snprintf(dump, sizeof(dump), "%s/host.bin", getenv("SCNSNAPDUMP"));
		snapDumpStatics(dump);
	}
	free(extra);
}

// Takes the snapshot's state in place of this run's; the test's own state back as it was then
static void snapRestore(const char* path, HarnessState* out)
{
	// (other blocks first: this run's own come at other addresses than the host's)
	for (int i = 0; i < 97; i++)
		if (!malloc(64 + (size_t)i * 40))
			break;
	void* extra = NULL;
	size_t n = 0;
	if (!snapReadFile(path, snapLoadAsset, NULL, &extra, &n) || n < sizeof(HarnessState)) {
		printf("restore from %s FAILED: %s\n", path, snapError() ? snapError() : "no test state");
		exit(1);
	}
	sceneSnapRestored();
	*out = *(HarnessState*)extra;
	const QueuePlace* q = (const QueuePlace*)((HarnessState*)extra + 1);
	for (int i = 0; i < out->queueCount; i++) {
		SiteQueue* sq = queueFor(q[i].key, true);
		if (sq)
			sq->next = q[i].next;
	}
	gHiddenNext = out->hiddenNext;
	SnapStats st = snapStats();
	printf("restored frame %d from %s: %d pointers fixed (%d moved), %d kept\n", out->frame, path, st.pointersFixed,
	       st.pointersMoved, st.pointersKept);
	if (getenv("SCNSNAPDUMP")) {
		char dump[512];
		snprintf(dump, sizeof(dump), "%s/join.bin", getenv("SCNSNAPDUMP"));
		snapDumpStatics(dump);
	}
	free(extra);
}

int main(int argc, char** argv)
{
	snapRegisterTest();
	if (getenv("SCNRESTORE")) // (the joining run's memory laid out unlike the host's from the start)
		for (int i = 0; i < 211; i++)
			if (!malloc(24 + (size_t)(i * 7919) % 5000))
				break;
	gPlayerSetLoader = loadSetForCutscene; // (radical mode's flash)
	gLevelCompleteInfoHook = printLevelCompleteInfo;
	if (argc < 7) {
		fprintf(stderr, "usage: scene_test <romfsDir> <stage.stg> <level.lvl> <character> <trace.scn> <trace.rng> [frames] [-v]\n");
		return 2;
	}
	const char* romfs = argv[1];
	int maxFrames = argc > 7 ? atoi(argv[7]) : 0;
	bool verbose = argc > 8 && !strcmp(argv[8], "-v");
	if (getenv("SCNSOUNDS"))
		gPlaySoundHook = printSound;
	// (the options the recording was made with: SCNAUTOBACK=1 Automatic back attacks on, SCNFLICK=1 Sprint on analog
	// flick on)
	if (getenv("SCNAUTOBACK") && atoi(getenv("SCNAUTOBACK")))
		gAutoBackAttack = true;
	if (getenv("SCNFLICK") && atoi(getenv("SCNFLICK"))) // (Sprint on analog flick on)
		gSprintOnAnalogFlickOverride = 1;

	// (a survival run's next dimension: its level and stage loaded in place of the last's, the run going on from the
	// frame of the switch)
	const char* lvlPath = argv[3];
	const char* stgPath = argv[2];
	static HarnessState peek; // (a survival snapshot's: its dimension's level and stage, loaded in place of the first's)
	if (getenv("SCNRESTORE")) {
		void* e = NULL;
		size_t n = 0;
		if (snapPeekExtra(getenv("SCNRESTORE"), &e, &n) && n >= sizeof(HarnessState)) {
			peek = *(HarnessState*)e;
			if (peek.survival) {
				lvlPath = peek.lvl;
				stgPath = peek.stg;
			}
		}
		free(e);
	}
	static char nextLvlPath[512], nextStgPath[512];
	int resumeFrame = -1;
	bool traceLoaded = false;
reload:;
	// (a survival dimension's level: what's made from it forgotten at the next switch, as the 3DS frees it there; this
	// harness keeps it in memory)
	snapSetTag(1);
	gInSetup = true; // (a next dimension's setup: the recording's draws of the switch, labeled as a setup's)
	size_t size;
	uint8_t* lvl = readAll(lvlPath, &size);
	size_t lzHead, lzSize = lz11Size(lvl, size, &lzHead); // (tools/pack_level.py's are LZ11)
	if (lzSize) {
		uint8_t* d = malloc(lzSize);
		if (!d || !lz11Decode(lvl + lzHead, size - lzHead, d, lzSize)) {
			fprintf(stderr, "%s: broken LZ11\n", lvlPath);
			return 2;
		}
		free(lvl);
		lvl = d;
		size = lzSize;
	}
	static uint8_t* lastLvl;
	if (lastLvl)
		snapAssetForget(lastLvl);
	lastLvl = lvl;
	snapAsset(lvlPath, lvl, size);
	const LvlHeader* lh = (const LvlHeader*)lvl;
	if (lh->magic != LVL_MAGIC) {
		fprintf(stderr, "%s: not a level file\n", lvlPath);
		return 2;
	}
	const LvlObject* objs = (const LvlObject*)(lvl + lh->objectsOffset);
	// (a survival dimension's level: its survival section)
	const LvlSurvival* sv = lh->survivalOffset ? (const LvlSurvival*)(lvl + lh->survivalOffset) : NULL;
	bool survival = sv != NULL;
	const LvlSurvivalPortal* survPortalData = (const LvlSurvivalPortal*)(lvl + lh->survivalPortalsOffset);
	SurvivalPortal* survPortals = SNAP_CALLOC(lh->survivalPortalCount ? lh->survivalPortalCount : 1, SurvivalPortal);
	// (SCNSTORY=1: a story mode game, as the game's GameMode: the level given its story mode export)
	bool story = getenv("SCNSTORY") && atoi(getenv("SCNSTORY"));
	const LvlEnemy* enemies = (const LvlEnemy*)(lvl + lh->enemiesOffset);
	const LvlCamBlock* blocks = (const LvlCamBlock*)(lvl + lh->camBlocksOffset);
	const LvlWave* waves = (const LvlWave*)(lvl + lh->wavesOffset);
	const LvlWave* endBlocks = (const LvlWave*)(lvl + lh->endBlocksOffset);
	static LevelGroups groups;
	enemySetBossGroups(&groups);
	groups = (LevelGroups){ (const LvlGroup*)(lvl + lh->groupsOffset), (const int32_t*)(lvl + lh->groupMembersOffset),
	                       (int)lh->groupCount };
	gSettings = *(const LvlSettings*)(lvl + lh->settingsOffset);
	flashBuildSettingsAnims();

	char path[512];
	snprintf(path, sizeof(path), "%s/attacks.bin", romfs);
	uint8_t* atk = readAll(path, &size);
	snapAsset("attacks.bin", atk, size);
	static AttackList attacks; // (static: the scenes and objects keep its address, the same in every run)
	attacks = (AttackList){ (const AttackStats*)(atk + 12), (int)((const uint32_t*)atk)[2] };

	snprintf(path, sizeof(path), "%s/characters.bin", romfs);
	uint8_t* chars = readAll(path, &size);
	snapAsset("characters.bin", chars, size);
	const TchrHeader* ch = (const TchrHeader*)chars;
	const TchrCharacter* chr = NULL;
	for (int i = 0; i < ch->count; i++)
		if (!strcmp(((const TchrCharacter*)(ch + 1))[i].name, argv[4]))
			chr = &((const TchrCharacter*)(ch + 1))[i];
	if (!chr) {
		fprintf(stderr, "no character %s\n", argv[4]);
		return 2;
	}

	static Trace trace;
	if (!traceLoaded) { // (once for the run: a next dimension's level carries on through them)
		loadTrace(argv[5], &trace);
		loadRandomLog(argv[6]);
		traceLoaded = true;
	}

	// The rooms (one scene each, object for object in the game's order), their stages and cameras.
	int nall = (int)lh->objectCount, nobj = 0; // all objects (pooled ones last); the rooms' own
	while (nobj < nall && !(objs[nobj].flags & LVL_OBJ_POOLED))
		nobj++;
	const LvlRoom* rooms = (const LvlRoom*)(lvl + lh->roomsOffset);
	gRoomCount = lh->roomCount ? (int)lh->roomCount : 1;
	for (int rm = 0; rm < gRoomCount; rm++) {
		gRoomFirst[rm] = lh->roomCount ? rooms[rm].firstObject : 0;
		gRoomObjects[rm] = lh->roomCount ? rooms[rm].objectCount : nobj;
		char stagePath[512];
		if (lh->roomCount)
			snprintf(stagePath, sizeof(stagePath), "%s/%s", romfs, rooms[rm].stagePath);
		else
			snprintf(stagePath, sizeof(stagePath), "%s", stgPath);
		const float* camPath;
		int pathCount;
		float camX, camY;
		loadStage(stagePath, &gMaps[rm], &camPath, &pathCount, &camX, &camY);
		cameraInit(&gCams[rm], camPath, pathCount, (float)(gMaps[rm].width * gMaps[rm].tileSize),
		           (float)(gMaps[rm].height * gMaps[rm].tileSize), camX, camY);
		if (resumeFrame >= 0) // (a survival dimension switch: the scene before's lists freed, as the 3DS does)
			sceneFree(&gScenes[rm]);
		sceneInit(&gScenes[rm], &gCams[rm], &gMaps[rm], &attacks);
		if (getenv("SCNDIFF")) // (0 easy, 1 normal, 2 hard)
			gScenes[rm].difficulty = atoi(getenv("SCNDIFF"));
		gScenes[rm].story = story;
	}
	// (story mode: GameInfo.StartStage's challenges, the difficulty's, none completed before: a fresh save)
	Challenges* challengesOf = &gChallenges; // (the run's: the snapshot copies them)
	if (story) {
		challengesStart(challengesOf, &gSettings, getenv("SCNDIFF") ? atoi(getenv("SCNDIFF")) : 1, NULL);
		for (int rm = 0; rm < gRoomCount; rm++)
			gScenes[rm].challenges = challengesOf;
	}
	int room = 0;
	Scene* sc = &gScenes[0];
	StageCamera* cm = &gCams[0];
	CameraObject* co = &gCamObjs[0];
	CollisionMap* mp = &gMaps[0];
	(void)mp;
	enemyResetWanderSpots();
	const AnimSet* warningSet = loadSet(romfs, "anim/HUD/Warning/Warning.anm");
	enemySetWarningSet(warningSet);
	hazardSetWarningSet(warningSet);
	// (the oracle runs without settings: SettingsSaveGame.staticGrabEscapeType starts true; SCNGRABHOLD=1 for one
	// recorded with it false)
	gGrabEscapeMash = !(getenv("SCNGRABHOLD") && atoi(getenv("SCNGRABHOLD")));
	const LvlSpawner* spawnerData = (const LvlSpawner*)(lvl + lh->spawnersOffset);
	const LvlPool* poolData = (const LvlPool*)(lvl + lh->poolsOffset);
	AnimatedSpawner* spawners = SNAP_CALLOC(lh->spawnerCount ? lh->spawnerCount : 1, AnimatedSpawner);
	Enemy* enemyObjs = SNAP_CALLOC(lh->enemyCount, Enemy);
	const LvlProjectile* projData = (const LvlProjectile*)(lvl + lh->projectilesOffset);
	Projectile* projObjs = SNAP_CALLOC(lh->projectileCount ? lh->projectileCount : 1, Projectile);
	const LvlBreakable* brkData = (const LvlBreakable*)(lvl + lh->breakablesOffset);
	Breakable* brkObjs = SNAP_CALLOC(lh->breakableCount ? lh->breakableCount : 1, Breakable);
	CamBlock* blockObjs = SNAP_CALLOC(lh->camBlockCount, CamBlock);
	const LvlTrigger3D* trigData = (const LvlTrigger3D*)(lvl + lh->trigger3DsOffset);
	Trigger3D* triggers = SNAP_CALLOC(lh->trigger3DCount ? lh->trigger3DCount : 1, Trigger3D);
	const LvlFX* fxData = (const LvlFX*)(lvl + lh->fxOffset);
	FX* fxObjs = SNAP_CALLOC(lh->fxCount ? lh->fxCount : 1, FX);
	const LvlBasicAnim* basicData = (const LvlBasicAnim*)(lvl + lh->basicAnimsOffset);
	BasicAnim* basicObjs = SNAP_CALLOC(lh->basicAnimCount ? lh->basicAnimCount : 1, BasicAnim);
	const LvlTexture* textureData = (const LvlTexture*)(lvl + lh->texturesOffset);
	TextureObject* textureObjs = SNAP_CALLOC(lh->textureCount ? lh->textureCount : 1, TextureObject);
	const LvlPickup* pickupData = (const LvlPickup*)(lvl + lh->pickupsOffset);
	Pickup* pickupObjs = SNAP_CALLOC(lh->pickupCount ? lh->pickupCount : 1, Pickup);
	int balloonCoordCount = 0;
	for (int i = 0; i < nall; i++)
		balloonCoordCount += objs[i].kind == LVL_OBJ_BALLOON_COORDINATOR;
	BalloonCoordinator* balloonCoords = SNAP_CALLOC(balloonCoordCount ? balloonCoordCount : 1, BalloonCoordinator);
	balloonCoordCount = 0;
	const LvlExotic* exoticData = (const LvlExotic*)(lvl + lh->exoticsOffset);
	LeatherheadTrap* traps = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, LeatherheadTrap);
	FrogCoaster* coasters = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, FrogCoaster);
	VacuumPortal* portals = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, VacuumPortal);
	MouserFactory* factories = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, MouserFactory);
	FireLinkParticle* fireLinks = SNAP_CALLOC(lh->exoticCount ? lh->exoticCount : 1, FireLinkParticle);
	const LvlSpawnCoordinator* coordData = (const LvlSpawnCoordinator*)(lvl + lh->spawnCoordinatorsOffset);
	SpawnCoordinator* coordObjs = SNAP_CALLOC(lh->spawnCoordinatorCount ? lh->spawnCoordinatorCount : 1, SpawnCoordinator);
	const LvlHazard* hazardData = (const LvlHazard*)(lvl + lh->hazardsOffset);
	Hazard* hazardObjs = SNAP_CALLOC(lh->hazardCount ? lh->hazardCount : 1, Hazard);
	gRomfs = romfs;
	CutsceneLibrary cutsceneLib = {
		(const LvlCutscene*)(lvl + lh->cutscenesOffset), (const LvlCutsceneCast*)(lvl + lh->cutsceneCastsOffset),
		(const LvlCutsceneAction*)(lvl + lh->cutsceneActionsOffset),
		(const LvlCutsceneVO*)(lvl + lh->cutsceneVOsOffset),
	};
	const LvlCutscenePlayer* cutscenePlayerData = (const LvlCutscenePlayer*)(lvl + lh->cutscenePlayersOffset);
	CutscenePlayer* cutscenePlayers = SNAP_CALLOC(lh->cutscenePlayerCount ? lh->cutscenePlayerCount : 1, CutscenePlayer);
	const LvlParticleFX* pfxData = (const LvlParticleFX*)(lvl + lh->particleFXOffset);
	ParticleFX* pfxObjs = SNAP_CALLOC(lh->particleFXCount ? lh->particleFXCount : 1, ParticleFX);
	static ParticleLibrary plib;
	plib.projects = (const LvlParticleProject*)(lvl + lh->particleProjectsOffset);
	plib.emitterInstances = (const LvlEmitterInstance*)(lvl + lh->emitterInstancesOffset);
	plib.emitterPatterns = (const LvlEmitterPattern*)(lvl + lh->emitterPatternsOffset);
	plib.particleInstances = (const LvlParticleInstance*)(lvl + lh->particleInstancesOffset);
	plib.particlePatterns = (const LvlParticlePattern*)(lvl + lh->particlePatternsOffset);
	const AnimSet** patternSets = calloc(lh->particlePatternCount ? lh->particlePatternCount : 1, sizeof(AnimSet*));
	for (uint32_t i = 0; i < lh->particlePatternCount; i++)
		if (plib.particlePatterns[i].animSet[0])
			patternSets[i] = loadSet(romfs, plib.particlePatterns[i].animSet);
	plib.patternSets = patternSets;
	WaveProxy* proxies = SNAP_CALLOC((size_t)nobj, WaveProxy);
	Bumper* bumpers = SNAP_CALLOC((size_t)nobj, Bumper);
	// The boards (VehicleSpawner.Init and the riding enemies' classes load them)
	vehicleSetAnimSet(VEHICLE_CHEAPSKATE_FOOT, loadSet(romfs, "anim/Objects/FootBoard/FootBoard.anm"));
	vehicleSetAnimSet(VEHICLE_CHEAPSKATE_PLAYER, loadSet(romfs, "anim/Objects/Cheapskate/Cheapskate.anm"));
	vehicleSetAnimSet(VEHICLE_HOVER_CHEAPSKATE_FOOT, loadSet(romfs, "anim/Objects/FootBoard_Flying/FootBoard_Flying.anm"));
	vehicleSetAnimSet(VEHICLE_HOVER_CHEAPSKATE_PLAYER, loadSet(romfs, "anim/Objects/CheapskateFlying/CheapskateFlying.anm"));
	// (How To Play: its HUD runs the sequences, the first room's scene the only one)
	bool htp = lh->howToPlayCount > 0;
	const LvlHowToPlaySequence* htpData = (const LvlHowToPlaySequence*)(lvl + lh->howToPlayOffset);
	if (htp) {
		HtpHost host = { htpSpawnPlayer, htpDespawnPlayer, &gScenes[0] };
		howToPlayInit(&gHtp, &gScenes[0], &host, story);
		plainCameraInit(&gHtpCamera, (float)(gMaps[0].width * gMaps[0].tileSize), (float)(gMaps[0].height * gMaps[0].tileSize));
		howToPlaySetGroups(&groups);
		gScenes[0].hudTick = htpHudTick;
		gScenes[0].hudTickCtx = &gHtp;
		gScenes[0].hudTickInFreezeFrame = true; // (HowToPlay.IgnoreFreezeFrame)
		gScenes[0].plainCamera = true; // (its GameCamera2d)
	}
	AutoScroll* autoScrolls = SNAP_CALLOC(lh->autoScrollCount + 1, AutoScroll);
	Sequencer* sequencers = SNAP_CALLOC(lh->sequencerCount + 1, Sequencer);
	Arrangement* arrangements = SNAP_CALLOC(lh->arrangementCount + 1, Arrangement);
	VehicleSpawner* vehicleSpawners = SNAP_CALLOC(lh->vehicleSpawnerCount + 1, VehicleSpawner);
	StaticHazard* staticHazards = SNAP_CALLOC(lh->staticHazardCount + 1, StaticHazard);
	RoomExit* roomExits = SNAP_CALLOC(lh->roomExitCount + 1, RoomExit);
	// Each room's objects into its scene, then the pools' (made in the first room's: spawned, they join the current one)
	for (int i = 0; i < nall; i++) {
		const LvlObject* o = &objs[i];
		room = 0;
		for (int rm = 0; rm < gRoomCount; rm++)
			if (i >= gRoomFirst[rm] && i < gRoomFirst[rm] + gRoomObjects[rm])
				room = rm;
		sc = &gScenes[room], cm = &gCams[room], co = &gCamObjs[room], mp = &gMaps[room];
		if (o->kind == LVL_OBJ_PLAYER_SPAWN)
			sceneAddSpawnPoint(sc, o->data, (Vec3){ o->pos[0], o->pos[1], o->pos[2] });
		if (o->kind == LVL_OBJ_ENEMY) {
			const LvlEnemy* e = &enemies[o->data];
			enemyInit(&enemyObjs[o->data], e, o, loadSet(romfs, e->e.animSet),
			          e->e.equipmentAnimSet[0] ? loadSet(romfs, e->e.equipmentAnimSet) : NULL,
			          (const LvlEquipPair*)(lvl + lh->equipPairsOffset), &attacks, sc);
			if (e->e.shieldAnimSet[0])
				enemyInitShield(&enemyObjs[o->data], loadSet(romfs, e->e.shieldAnimSet));
			if (e->e.boss >= 0 && (uint32_t)e->e.boss < lh->bossCount) {
				const LvlBoss* bd = (const LvlBoss*)(lvl + lh->bossesOffset) + e->e.boss;
				// (Baxter's: his shield; ChromeDome's: his POV view)
				const char* overlay = bd->blastFXAnimSet[0] ? bd->blastFXAnimSet : bd->bxShieldAnimSet[0] ? bd->bxShieldAnimSet : bd->stSpecialFXAnimSet[0] ? bd->stSpecialFXAnimSet : bd->cdPOVAnimSet;
				enemyInitBoss(&enemyObjs[o->data], bd, overlay[0] ? loadSet(romfs, overlay) : NULL, &attacks);
			}
		} else if (o->kind == LVL_OBJ_CAMBLOCK) {
			const LvlCamBlock* b = &blocks[o->data];
			camBlockInit(&blockObjs[o->data], b, waves + b->firstWave, endBlocks + b->firstEndBlock, &groups, o, sc);
		} else if (o->kind == LVL_OBJ_BUMPER) {
			bumperInit(&bumpers[i], sc, o->name, (Vec3){ o->pos[0], o->pos[1], o->pos[2] }, o->startActive,
			           (BodyBox){ o->box.x, o->box.y, o->box.w, o->box.h }, o->flags);
		} else if (o->kind == LVL_OBJ_CAMERA) {
			cameraObjectInit(co, o, sc);
		} else if (o->kind == LVL_OBJ_PROJECTILE) {
			const LvlProjectile* pd = &projData[o->data];
			projectileInit(&projObjs[o->data], pd, o, loadSet(romfs, pd->animSet), &attacks, &plib, sc);
		} else if (o->kind == LVL_OBJ_BREAKABLE) {
			const LvlBreakable* bd = &brkData[o->data];
			breakableInit(&brkObjs[o->data], bd, o, loadSet(romfs, bd->b.animSet), &attacks, sc);
		} else if (o->kind == LVL_OBJ_BASICANIM) {
			basicAnimInit(&basicObjs[o->data], &basicData[o->data], o,
			              basicData[o->data].animSet[0] ? loadSet(romfs, basicData[o->data].animSet) : NULL, sc);
		} else if (o->kind == LVL_OBJ_TEXTURE) {
			textureObjectInit(&textureObjs[o->data], &textureData[o->data], o, sc);
		} else if (o->kind == LVL_OBJ_PICKUP) {
			pickupInit(&pickupObjs[o->data], &pickupData[o->data], o, loadSet(romfs, pickupData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_HAZARD) {
			hazardInit(&hazardObjs[o->data], &hazardData[o->data], o,
			           hazardData[o->data].animSet[0] ? loadSet(romfs, hazardData[o->data].animSet) : animEmptySet(), &attacks, sc);
			if (hazardData[o->data].isLavaPit) // (its cover and embers)
				hazardInitLavaPit(&hazardObjs[o->data], loadSet(romfs, hazardData[o->data].overlayAnimSet),
				                  loadSet(romfs, hazardData[o->data].embersAnimSet));
		} else if (o->kind == LVL_OBJ_AUTOSCROLL) {
			autoScrollInit(&autoScrolls[o->data], (const LvlAutoScroll*)(lvl + lh->autoScrollsOffset) + o->data, o, sc);
			if (getenv("SCNLAYERS")) // (the backdrop, drawing only: loaded just to compare it)
				autoScrollLoadLayers(&autoScrolls[o->data], loadSetForCutscene);
		} else if (o->kind == LVL_OBJ_SEQUENCER) {
			sequencerInit(&sequencers[o->data], (const LvlSequencer*)(lvl + lh->sequencersOffset) + o->data, o, sc);
		} else if (o->kind == LVL_OBJ_ARRANGEMENT) {
			arrangementInit(&arrangements[o->data], (const LvlArrangement*)(lvl + lh->arrangementsOffset) + o->data, o,
			                sc);
		} else if (o->kind == LVL_OBJ_STATIC_HAZARD) {
			const LvlStaticHazard* hd = (const LvlStaticHazard*)(lvl + lh->staticHazardsOffset) + o->data;
			if (hd->isBaxterLaser)
				baxterLaserInit(SNAP_CALLOC(1, BaxterLaser), hd, o, loadSet(romfs, hd->animSet), sc);
			else
				staticHazardInit(&staticHazards[o->data], hd, o, loadSet(romfs, hd->animSet), &attacks, sc);
		} else if (o->kind == LVL_OBJ_VEHICLE_SPAWNER) {
			vehicleSpawnerInit(&vehicleSpawners[o->data], (const LvlVehicleSpawner*)(lvl + lh->vehicleSpawnersOffset) + o->data,
			                   o, sc);
		} else if (o->kind == LVL_OBJ_SPAWN_COORDINATOR) {
			spawnCoordinatorInit(&coordObjs[o->data], &coordData[o->data], o, loadSet(romfs, coordData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_FX) {
			fxInit(&fxObjs[o->data], &fxData[o->data], o, loadSet(romfs, fxData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_PARTICLEFX) {
			particleFXInit(&pfxObjs[o->data], &pfxData[o->data], o, &plib, sc);
		} else if (o->kind == LVL_OBJ_TRIGGER3D) {
			trigger3DInit(&triggers[o->data], &trigData[o->data], o, sc);
		} else if (o->kind == LVL_OBJ_SPAWNER) {
			const LvlSpawner* sd = &spawnerData[o->data];
			spawnerInit(&spawners[o->data], sd, o, loadSet(romfs, sd->animSet), sc);
		} else if (o->kind == LVL_OBJ_ROOM_EXIT) {
			roomExitInit(&roomExits[o->data], (const LvlRoomExit*)(lvl + lh->roomExitsOffset) + o->data, o, sc);
		} else if (o->kind == LVL_OBJ_BALLOON_COORDINATOR) {
			balloonCoordinatorInit(&balloonCoords[balloonCoordCount++], o, sc);
		} else if (o->kind == LVL_OBJ_LEATHERHEAD_TRAP) {
			leatherheadTrapInit(&traps[o->data], &exoticData[o->data], o, loadSet(romfs, exoticData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_MOUSER_FACTORY) {
			mouserFactoryInit(&factories[o->data], &exoticData[o->data], o, loadSet(romfs, exoticData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_FIRE_LINK_PARTICLE) {
			fireLinkParticleInit(&fireLinks[o->data], &exoticData[o->data], o, loadSet(romfs, exoticData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_VACUUM_PORTAL) {
			vacuumPortalInit(&portals[o->data], &exoticData[o->data], o, loadSet(romfs, exoticData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_FROG_COASTER) {
			frogCoasterInit(&coasters[o->data], &exoticData[o->data], o, loadSet(romfs, exoticData[o->data].animSet), sc);
		} else if (o->kind == LVL_OBJ_CUTSCENE_PLAYER) {
			cutscenePlayerInit(&cutscenePlayers[o->data], &cutscenePlayerData[o->data], &cutsceneLib, o, loadSetForCutscene,
			                   sc);
		} else if (o->kind == LVL_OBJ_HOWTOPLAY_SEQUENCE && htp) {
			sceneAdd(sc, howToPlayAddSequence(&gHtp, o, &htpData[o->data]));
		} else if (o->kind == LVL_OBJ_SURVIVAL_PORTAL) {
			survivalPortalInit(&survPortals[o->data], &survPortalData[o->data], o, loadSet(romfs, survPortalData[o->data].animSet), sc);
		} else {
			waveProxyInit(&proxies[i], o, isWaveObjectType(o->type), sc);
		}
	}
	// The pools, in every room's scene (one's copies of a room's object only in that room's: elsewhere it's empty,
	// keeping the pools' indices)
	for (int rm = 0; rm < gRoomCount; rm++)
	for (uint32_t i = 0; i < lh->poolCount && i < SCENE_MAX_POOLS; i++) {
		sc = &gScenes[rm];
		ScenePool* sp = &sc->pools[sc->poolCount++];
		sp->key = poolData[i].key;
		sp->sceneObject = poolData[i].sceneObject;
		sp->objects = &sc->poolObjects[sc->poolObjectCount];
		if (poolData[i].sceneObject >= 0 && poolData[i].sceneRoom != rm) {
			sp->sceneObject = -1; // (its object's index is another room's)
			continue;
		}
		for (int k = 0; k < poolData[i].count && sc->poolObjectCount < SCENE_MAX_POOLED_OBJECTS; k++, sc->poolObjectCount++) {
			const LvlObject* o = &objs[poolData[i].firstObject + k];
			sp->objects[sp->count++] = o->kind == LVL_OBJ_PROJECTILE ? &projObjs[o->data].c.obj
			                         : o->kind == LVL_OBJ_FX         ? &fxObjs[o->data].obj
			                         : o->kind == LVL_OBJ_PARTICLEFX ? &pfxObjs[o->data].obj
			                         : o->kind == LVL_OBJ_HAZARD     ? &hazardObjs[o->data].c.obj
			                         : o->kind == LVL_OBJ_SPAWNER    ? &spawners[o->data].obj
			                         : o->kind == LVL_OBJ_PICKUP     ? &pickupObjs[o->data].obj
			                         : o->kind == LVL_OBJ_BREAKABLE  ? &brkObjs[o->data].c.obj
			                         : o->kind == LVL_OBJ_FIRE_LINK_PARTICLE ? &fireLinks[o->data].obj
			                                                         : &enemyObjs[o->data].c.obj;
		}
	}
	gGrowAttacks = &attacks;
	gGrowParticles = &plib;
	gLoaded = (LoadedArrays){ proxies, enemyObjs, brkObjs };
	// CameraBlockSequencer.Init: its blocks (all of them in its scene by now)
	for (int rm = 0; rm < gRoomCount; rm++)
		for (int i = gRoomFirst[rm]; i < gRoomFirst[rm] + gRoomObjects[rm]; i++)
			if (objs[i].kind == LVL_OBJ_SEQUENCER)
				sequencerSetup(&sequencers[objs[i].data], &gScenes[rm]);
	// Cutscene.Init: the casts find their objects.
	for (uint32_t i = 0; i < lh->cutscenePlayerCount; i++)
		cutscenePlayerResolve(&cutscenePlayers[i]);
	// The intro brings the player in (SCNCOOP=<characters, comma separated>: the oracle's co-op players after it, P2 on).
	gChr = chr;
	gChars = ch;
	gPlayerSet = loadSet(romfs, chr->animSet);
	snprintf(gPlayers[0].tag, sizeof(gPlayers[0].tag), "|POOLED_%s_", argv[4]);
	gPlayerTotal = 1;
	if (getenv("SCNCOOP") && getenv("SCNCOOP")[0]) {
		char list[256];
		snprintf(list, sizeof(list), "%s", getenv("SCNCOOP"));
		for (char* name = strtok(list, ","); name; name = strtok(NULL, ",")) {
			const TchrCharacter* c = NULL;
			for (int i = 0; i < ch->count; i++)
				if (!strcmp(((const TchrCharacter*)(ch + 1))[i].name, name))
					c = &((const TchrCharacter*)(ch + 1))[i];
			if (!c || gPlayerTotal >= SCENE_MAX_PLAYERS) {
				fprintf(stderr, "SCNCOOP: no character %s (or too many players)\n", name);
				return 2;
			}
			StagePlayer* sp = &gPlayers[gPlayerTotal++];
			sp->chr = c;
			sp->set = loadSet(romfs, c->animSet);
			snprintf(sp->tag, sizeof(sp->tag), "|POOLED_%s_", name);
		}
	}
	if (trace.players != gPlayerTotal) {
		fprintf(stderr, "the trace has %d players, the run %d (SCNCOOP)\n", trace.players, gPlayerTotal);
		return 2;
	}
	gAttacks = &attacks;
	gLvl = lvl;
	for (int rm = 0; rm < gRoomCount; rm++) {
		gScenes[rm].sessionPlayerCount = gPlayerTotal;
		gScenes[rm].spawnPlayer = spawnPlayer;
		gScenes[rm].growPool = growPool;
		gScenes[rm].roomExit = onRoomExit;
		// The setup resets draw the game's values too (decorations start on random frames), then the rest of the
		// game's setup draws are skipped.
		gScenes[rm].randomOverride = replayRandom;
		gScenes[rm].randomUnrecorded = replayUnrecorded;
	}
	if (survival) {
		// GameInfo.StartSurvival (CharacterSelect's: the first dimension the wave randomizer picks, as the oracle's
		// SCNWAVESEED), then the dimension's context: SurvivalManager.LoadDimension's scene (spawner off, Init, Reset,
		// SwitchToScene: in play)
		if (resumeFrame < 0) // (a next dimension: the run's SurvivalInfo goes on)
			// (SCNDIMENSION set: the oracle's run forced into its first dimension, the level's here)
			survivalInfoStart(&gSurvInfo, sv, getenv("SCNWAVESEED") ? atoi(getenv("SCNWAVESEED")) : 1,
			                  getenv("SCNDIMENSION") && getenv("SCNDIMENSION")[0] ? sv->dimension : -1,
			                  getenv("SCNSKIPLEVEL") ? atoi(getenv("SCNSKIPLEVEL")) : 0); // (SurvivalInfo.SkipToLevel)
		if (getenv("SCNRESTORE") && peek.survival) // (restoring: the run's state comes with the snapshot)
			gSurvInfo.currentDimension = sv->dimension;
		if (gSurvInfo.currentDimension != sv->dimension) {
			fprintf(stderr, "the run starts in dimension %d, the level is %d\n", gSurvInfo.currentDimension, sv->dimension);
			return 2;
		}
		memset(&gSurv, 0, sizeof(gSurv));
		gSurv.s = &gScenes[0];
		gSurv.info = &gSurvInfo;
		gSurv.data = sv;
		gSurvival = &gSurv; // (GameMode Survival through the scene's setup)
		gMutationSetLoader = loadSetForCutscene;
		gScenes[0].spawnerOffOnStart = true;
		// (Scene2d.Init's reset, LoadDimension's reset, then SwitchToScene: the new scene is already the active one,
		// so it loses focus (pooled effects stopped and put away) and regains it)
		sceneReset(&gScenes[0]);
		sceneReset(&gScenes[0]);
		sceneLoseFocus(&gScenes[0]);
		sceneRegainFocus(&gScenes[0]);
	} else if (htp) {
		// (the How To Play's context: its scene loaded, Init, then Reset: the HUD's reset first, then the objects'. Its
		// scene file has the spawner off, the only one: its sequences spawn their players themselves)
		gScenes[0].spawnerOffOnStart = true;
		howToPlayReset(&gHtp);
		sceneReset(&gScenes[0]);
	} else if (gRoomCount == 1) {
		// (The game resets the stage's scene twice while it loads: its load's reset and out of play, then Stage.Reset's
		// reset and out of play, and SwitchToScene's out of play and back.)
		sceneReset(&gScenes[0]);
		sceneLoseFocus(&gScenes[0]);
		sceneReset(&gScenes[0]);
		sceneLoseFocus(&gScenes[0]);
		sceneLoseFocus(&gScenes[0]);
		sceneRegainFocus(&gScenes[0]);
	} else {
		// Stage.Init: each room loaded (its load's reset) and out of play; then Stage.Reset: each room reset and out of
		// play again, then the first one's turn (the last one leaving again)
		for (int rm = 0; rm < gRoomCount; rm++) {
			sceneReset(&gScenes[rm]);
			sceneLoseFocus(&gScenes[rm]);
		}
		for (int rm = 0; rm < gRoomCount; rm++) {
			sceneReset(&gScenes[rm]);
			sceneLoseFocus(&gScenes[rm]);
		}
		sceneLoseFocus(&gScenes[gRoomCount - 1]);
		sceneRegainFocus(&gScenes[0]);
	}
	for (int rm = 0; rm < gRoomCount; rm++)
		cameraObjectCollectBlocks(&gCamObjs[rm], &gScenes[rm]);
	room = 0;
	sc = &gScenes[0], cm = &gCams[0], co = &gCamObjs[0], mp = &gMaps[0];
	stageRoomsReset(&gStage);
	contextFadeReset();
	if (survival) {
		// SurvivalContext.Init (the manager: LoadDimension's rest), Reset; ContextManager.DoneLoading (from character
		// select's fade: faded out)
		SurvivalHost host = { .ctx = NULL, .switchContext = survSwitch, .playerInfo = survPlayerInfo, .setPlayerInfo = survSetPlayerInfo };
		survivalInit(&gSurv, &gSurvInfo, sc, sv, &groups, &host);
		survivalReset(&gSurv);
		sc->hudTick = survHudTick;
		sc->hudTickCtx = &gSurv;
		contextFadeOut(0, (const uint8_t[4]){ 0, 0, 0, 255 });
		gContextFade.requestFadeOut = false;
		survivalContextDoneLoading(&gSurvRun);
	}

#define pl gPlayer
	bool playerLive = false; // (P1 in the scene; the others: gPlayers[i].added)

	skipDrawsBefore(resumeFrame >= 0 ? resumeFrame : 0);
	gInSetup = false;
	const float dt = 1.0f / 60.0f;
	int frames = maxFrames > 0 && maxFrames < trace.frames ? maxFrames : trace.frames;
	// The game's players in the trace: "<class>|POOLED_<character>_<n>" (StagePlayer.tag).
	for (int i = 0; i < gPlayerTotal; i++) {
		gPlayers[i].traceIndex = -1;
		gPlayers[i].livesSet = false; // (SCNLIVES: again in a next dimension's run, as before co-op)
	}
	bool cameraTargetedBy[SCENE_MAX_PLAYERS] = { false };
	int firstFrame = resumeFrame >= 0 ? resumeFrame : 0;
	snapSetTag(0);
	if (getenv("SCNRESTORE") && resumeFrame < 0) {
		if (htp) {
			printf("SCNRESTORE: not for How To Play runs\n");
			return 2;
		}
		HarnessState hs;
		snapRestore(getenv("SCNRESTORE"), &hs);
		proxies = gLoaded.proxies;
		enemyObjs = gLoaded.enemies;
		brkObjs = gLoaded.breakables;
		room = hs.room;
		sc = &gScenes[room], cm = &gCams[room], co = &gCamObjs[room], mp = &gMaps[room];
		playerLive = hs.playerLive;
		memcpy(cameraTargetedBy, hs.cameraTargetedBy, sizeof(cameraTargetedBy));
		gWaveDraws = hs.waveDraws;
		gLastWaveMti = hs.lastWaveMti;
		firstFrame = hs.frame + 1;
	}
	int snapAt = getenv("SCNSNAP") ? atoi(getenv("SCNSNAP")) : -1;
	for (int f = firstFrame; f < frames; f++) {
		gFrame = f;
		{
			extern int gSurvivalDebugFrame;
			gSurvivalDebugFrame = f;
			if (getenv("SCNFRAMEBT") && f == atoi(getenv("SCNFRAMEBT"))) // (gdb: break scnSiteBreak at that frame's start)
				scnSiteBreak("frame");
		}
		const Row* r = &trace.rows[f];
		const Row* prev = f > 0 ? &trace.rows[f - 1] : r;
		// The game's players in the trace (from when its cutscene spawns them).
		for (int k = 0; k < r->nchars; k++) {
			const float* c = r->chars + k * C_COUNT;
			int who = playerForType(trace.types[(int)c[C_ID]]);
			if ((int)c[C_INDEX] >= gRoomObjects[room] && who >= 0)
				gPlayers[who].traceIndex = (int)c[C_INDEX];
		}
		// Wave objects not ported: their state from the game (as of the previous frame).
		for (int k = 0; !survival && k < prev->nwave; k++) {
			const float* w = prev->wave + k * 3;
			int idx = (int)w[0], gi = gRoomFirst[room] + idx; // (the room's own index; gi among all the objects)
			if (idx >= 0 && idx < gRoomObjects[room] && objs[gi].kind == LVL_OBJ_OTHER) {
				proxies[gi].obj.active = w[1] != 0;
				proxies[gi].blocking = w[2] != 0;
			}
		}
		static PlayerInput ins[SCENE_MAX_PLAYERS]; // (playerSetInput keeps a pointer: each player's own, for the frame)
		for (int i = 0; i < gPlayerTotal; i++) {
			StagePlayer* sp = &gPlayers[i];
			const float* h = r->in + i * H_CAMX;
			ins[i] = (PlayerInput){
				.analogX = h[H_AX], .analogY = h[H_AY], .digitalX = h[H_DX], .digitalY = h[H_DY],
				.analogPressedX = h[H_APX], .analogPressedY = h[H_APY],
				.digitalPressedX = h[H_DPX], .digitalPressedY = h[H_DPY],
				.held = (uint8_t)h[H_HELD], .pressed = (uint8_t)h[H_PRESSED],
			};
			if (sp->added)
				playerSetInput(&sp->p, &ins[i]);
			// SCNNP=1: always a ninja power stack, as the oracle run gave the game's players.
			if (sp->added && getenv("SCNNP") && !strcmp(getenv("SCNNP"), "1") && sp->p.ninjaPowerStacks == 0)
				sp->p.ninjaPowerStacks = 1;
			// SCNLIVES=<n>: each player's lives set to n once it's there, as the oracle run did.
			if (sp->added && !sp->livesSet && getenv("SCNLIVES")) {
				sp->p.lifeCount = atoi(getenv("SCNLIVES"));
				sp->livesSet = true;
			}
		}
		beginFrameDraws();
		if (survival) {
			// ContextManager.Tick (survivalContextFrame), SurvivalContext.Tick (the scene, then the manager), then
			// PlayerManager's and GameInfo's (SurvivalInfo.Tick)
			int fr;
			if (resumeFrame == f) {
				// (the switch's frame, the next dimension's context loaded: ContextManager.Tick goes on with its fade
				// and the new context's tick)
				contextFadeTick(dt);
				fr = gSurvRun.loadingState != SURV_CONTEXT_FADE_OUT ? SURVIVAL_FRAME_TICK : SURVIVAL_FRAME_FADE_OUT;
			} else {
				fr = survivalContextFrame(&gSurvRun, dt);
			}
			if (fr == SURVIVAL_FRAME_SWITCH) {
				// The context's switch (TravelToDimension): the old one's gone (the player's PlayerInfo kept), the next
				// dimension's level and stage loaded, its SurvivalContext's Init, Reset, Load, DoneLoading.
				const LvlSurvivalDimension* nd = &gSurvInfo.dims[gSurvInfo.currentDimension];
				char lower[16];
				snprintf(lower, sizeof(lower), "%s", nd->name);
				for (char* q = lower; *q; q++)
					*q = (char)tolower((unsigned char)*q);
				snprintf(nextLvlPath, sizeof(nextLvlPath), "%s/level/Survival_%s.lvl", romfs, nd->name);
				snprintf(nextStgPath, sizeof(nextStgPath), "%s/stage/Survival/Dimension_%s_BasePacked.stg", romfs, lower);
				for (int i = 0; i < gPlayerTotal; i++)
					if (gPlayers[i].added) {
						gPlayers[i].carry = playerSaveCarry(&gPlayers[i].p);
						gPlayers[i].carrying = true;
						gPlayers[i].added = false;
					}
				printf("  frame %d: dimension %s (level %d)\n", f, nd->name, gSurvInfo.level);
				lvlPath = nextLvlPath;
				stgPath = nextStgPath;
				resumeFrame = f;
				levelObjectsFree(sc);
				snapForgetTagged(1);
				goto reload;
			}
			if (fr == SURVIVAL_FRAME_TICK) {
				sceneTick(sc, dt);
				// (the player, a pooled object: out of the scene's list once inactive (the arena's cleanup); its
				// PlayerInfo keeps HP, lives, score for its next spawn, Reset in between)
				for (int i = 0; i < gPlayerTotal; i++)
					if (gPlayers[i].added && gPlayers[i].p.c.obj.disposed) {
						gPlayers[i].carry = playerSaveCarry(&gPlayers[i].p);
						gPlayers[i].carry.keepsPushback = true; // (the same pooled object: no Init on its next spawn)
						gPlayers[i].carrying = true;
						gPlayers[i].added = false;
					}
				playerLive = gPlayerAdded;
				if (!sc->frozeThisFrame) {
					sceneTickSpawner(sc, dt);
					playerLive = gPlayerAdded;
				}
				survivalTick(&gSurv, dt);
			}
			survivalInfoTick(&gSurvInfo, &gSurv, dt);
			goto survivalFrameDone;
		}
		contextFadeTick(dt); // (ContextManager.Tick's fade, before the game's frame)
		stageRoomsTickBefore(&gStage, sc, dt);
		sceneTick(sc, dt);
		playerLive = gPlayerAdded;
		bool anyAdded = false;
		for (int i = 0; i < gPlayerTotal; i++)
			anyAdded |= gPlayers[i].added;
		// The camera follows the players from when they're spawned (before that, it's where the game's is).
		if (anyAdded) {
			for (int i = 0; i < gPlayerTotal; i++)
				if (gPlayers[i].added && !cameraTargetedBy[i]) {
					const Player* p = &gPlayers[i].p;
					cameraAddTarget(cm, p->c.obj.pos.x, p->c.obj.pos.y, p->c.floorHeight);
					cameraTargetedBy[i] = true;
				}
			// (A freeze frame holds the cameras.)
			if (!sc->frozeThisFrame) {
				float points[SCENE_MAX_PLAYERS][2];
				int n = 0;
				for (int i = 0; i < gPlayerTotal; i++)
					if (gPlayers[i].added && playerCameraPoint(&gPlayers[i].p, &points[n][0], &points[n][1]))
						n++;
				if (n > 0)
					cameraUpdateGroup(cm, (const float (*)[2])points, n, dt);
				else
					cameraUpdateNoTarget(cm, dt);
			}
		} else if (htp) { // (its GameCamera2d following its players: checked against the game's below)
			if (!sc->frozeThisFrame) {
				float points[HTP_MAX_CHARS][2];
				int n = 0;
				for (int i = 0; i < gHtpCharCount; i++)
					if (gHtpChars[i].inScene && playerCameraPoint(&gHtpChars[i].p, &points[n][0], &points[n][1]))
						n++;
				plainCameraUpdate(&gHtpCamera, points, n, dt);
				cameraUpdateNoPlayer(cm); // (its first reset spent: the scene seen on screen)
			}
			cm->x = gHtpCamera.x;
			cm->y = gHtpCamera.y;
		} else {
			cm->x = r->head[H_CAMX];
			cm->y = r->head[H_CAMY];
			if (!sc->frozeThisFrame)
				cameraUpdateNoPlayer(cm);
			// (the camera shakes before anyone's in: its object's PostTick)
		}
		if (!sc->frozeThisFrame) {
			sceneTickSpawner(sc, dt); // (the player in, once the spawner's on)
			playerLive = gPlayerAdded;
		}
		if (htp)
			howToPlayControllersTick(&gHtp, dt); // (PlayerManager.Tick, after the scene's)
		// SCNHTP=1: the current How To Play sequence's event and display input whenever they change
		if (htp && getenv("SCNHTP") && gHtp.current >= 0) {
			const HtpSequence* q = &gHtp.all[gHtp.current];
			static int lastSeq = -1, lastEvent = -1, lastInput = -1;
			if (gHtp.current != lastSeq || q->eventIndex != lastEvent || q->displayInputIndex != lastInput) {
				printf("  f%d sequence %s event %d input %d freeze %.3f\n", f, q->name, q->eventIndex, q->displayInputIndex,
				       sc->freezeFrameDuration);
				lastSeq = gHtp.current, lastEvent = q->eventIndex, lastInput = q->displayInputIndex;
			}
		}
		// SCNHTPSTATS=1: 60 frames into each sequence, its players' panel numbers (as the oracle prints them)
		if (htp && getenv("SCNHTPSTATS")) {
			static int statsSeq = -1, statsAt = -1;
			if (gHtp.current != statsSeq) {
				statsSeq = gHtp.current;
				statsAt = f + 60;
			}
			if (f + 1 == statsAt)
				for (int i = 0; i < gHtpCharCount; i++) {
					const Player* p = &gHtpChars[i].p;
					if (gHtpChars[i].inScene && p->c.obj.active)
						printf("    f%d %s score %d lives %d hp %d/%d stacks %d/%d pl %d\n", f + 1, gHtpChars[i].chr->name,
						       p->score, p->lifeCount, p->c.hp, p->c.maxHP, p->ninjaPowerStacks, p->maxNPStacks,
						       p->powerLevel);
				}
		}
		// Stage.Tick, after the scene's: faded out, on to the next room
		{
			const char* entrance = NULL;
			int to = stageRoomsTickAfter(&gStage, sc, dt, &entrance);
			if (to >= 0 && to < gRoomCount) {
				Scene* from = sc;
				// (Player.LoseFocus: out of the old room; each player info's state goes on to the next room's player)
				for (int i = 0; i < gPlayerTotal; i++) {
					StagePlayer* sp = &gPlayers[i];
					if (sp->added) {
						sp->carry = playerSaveCarry(&sp->p);
						sp->carrying = true;
						sceneRemovePlayer(from, &sp->p);
					}
					sp->added = false;
					cameraTargetedBy[i] = false;
				}
				playerLive = false;
				room = to;
				sc = &gScenes[room], cm = &gCams[room], co = &gCamObjs[room], mp = &gMaps[room];
				// StageRoom.Entrances by name, else its default (the last entrance or spawn point in its list)
				Vec3 entrancePos = { 0, 0, 0 };
				bool named = false;
				for (int i = gRoomFirst[room]; i < gRoomFirst[room] + gRoomObjects[room]; i++)
					if (objs[i].kind == LVL_OBJ_ROOM_ENTRANCE || objs[i].kind == LVL_OBJ_PLAYER_SPAWN) {
						if (!named)
							entrancePos = (Vec3){ objs[i].pos[0], objs[i].pos[1], objs[i].pos[2] };
						if (entrance && !strcmp(objs[i].name, entrance)) {
							entrancePos = (Vec3){ objs[i].pos[0], objs[i].pos[1], objs[i].pos[2] };
							named = true;
						}
					}
				stageRoomsSwitch(from, sc, entrancePos);
				playerLive = gPlayerAdded;
			}
		}

	survivalFrameDone:
		// SCNLIST=<frame>: our scene's list that frame (index, name, kind, active)
		if (getenv("SCNLIST") && atoi(getenv("SCNLIST")) == f)
			for (int k = 0; k < sc->objectCount; k++)
				printf("  list #%d %s kind %d active %d pooled %d\n", k, sc->objects[k]->name ? sc->objects[k]->name : "?",
				       sc->objects[k]->kind, sc->objects[k]->active, sc->objects[k]->pooled);
		// SCNOBJ=<name part> SCNOBJF=<first frame> [SCNOBJN=<frames>]: those objects' position, activity and on-screen flag
		if (getenv("SCNOBJ") && f >= atoi(getenv("SCNOBJF") ? getenv("SCNOBJF") : "0") &&
		    f < atoi(getenv("SCNOBJF") ? getenv("SCNOBJF") : "0") + (getenv("SCNOBJN") ? atoi(getenv("SCNOBJN")) : 10))
			for (int k = 0; k < sc->objectCount; k++) {
				const SceneObject* o = sc->objects[k];
				if (o->name && strstr(o->name, getenv("SCNOBJ")))
					printf("  f%d obj #%d %s active %d vis %d pos (%.3f %.3f %.3f) cam (%.1f %.1f)\n", f, k, o->name, o->active,
					       o->visibleOnScreen, o->pos.x, o->pos.y, o->pos.z, sc->camera ? sc->camera->x : 0, sc->camera ? sc->camera->y : 0);
			}
		// SCNPICK=<first frame> [SCNPICKN=<frames>]: the active pickups' state, target player, position (as the oracle's)
		if (getenv("SCNPICK") && f >= atoi(getenv("SCNPICK")) && f < atoi(getenv("SCNPICK")) + (getenv("SCNPICKN") ? atoi(getenv("SCNPICKN")) : 10))
			for (int k = 0; k < sc->objectCount; k++) {
				const SceneObject* o = sc->objects[k];
				if (o->kind != OBJ_PICKUP || !o->active)
					continue;
				const Pickup* pk = (const Pickup*)o;
				printf("  f%d PICK %s state %d target %d pos {X:%g Y:%g Z:%g} players", f, o->name ? o->name : "?", pk->state,
				       pk->targetPlayer ? pk->targetPlayer->playerId : -1, (double)o->pos.x, (double)o->pos.y, (double)o->pos.z);
				for (int i = 0; i < sc->playerCount; i++)
					printf(" %d:{X:%g Y:%g Z:%g} st %d", sc->players[i]->playerId, (double)sc->players[i]->c.obj.pos.x,
					       (double)sc->players[i]->c.obj.pos.y, (double)sc->players[i]->c.obj.pos.z, sc->players[i]->c.state);
				printf("\n");
			}
		// SCNENEMY=<name part> SCNENEMYF=<first frame> [SCNENEMYN=<frames>]: those enemies' target, seek destination, state
		// (as the oracle prints them)
		if (getenv("SCNENEMY") && f >= atoi(getenv("SCNENEMYF") ? getenv("SCNENEMYF") : "0") &&
		    f < atoi(getenv("SCNENEMYF") ? getenv("SCNENEMYF") : "0") + (getenv("SCNENEMYN") ? atoi(getenv("SCNENEMYN")) : 10))
			for (int k = 0; k < sc->objectCount; k++) {
				const SceneObject* o = sc->objects[k];
				if (o->kind != OBJ_ENEMY || !o->active || !o->name || !strstr(o->name, getenv("SCNENEMY")))
					continue;
				const Enemy* e = (const Enemy*)o;
				char seek[64] = "-";
				if (e->hasSeekDestination)
					snprintf(seek, sizeof(seek), "{X:%g Y:%g}", (double)e->seekDestination[0], (double)e->seekDestination[1]);
				printf("  f%d ENEMY %s target %d seek %s pos {X:%g Y:%g Z:%g} state %d anim %s players", f, o->name,
				       e->target ? e->target->playerId : -1, seek, (double)o->pos.x, (double)o->pos.y, (double)o->pos.z,
				       e->c.state, animatorName(&e->c.anim) ? animatorName(&e->c.anim) : "?");
				for (int i = 0; i < sc->playerCount; i++) {
					const Player* q = sc->players[i];
					printf(" %d:%.9g,%.9g dead %d ko %d", q->playerId, (double)q->c.obj.pos.x, (double)q->c.obj.pos.y,
					       charIsDead(&q->c), q->c.cvt->isInStateKO(&q->c));
				}
				printf("\n");
			}
		// The frame's Render: what the game reads back from it (ChromeDome's fist on the camera, a mutation's facing)
		enemyChromeDomeRender(sc);
		playerMutationRender(sc);

		// SCNLAYERS=<every n frames>: the autoscroll backdrop's layers and their active sprites (as the oracle prints them)
		if (getenv("SCNLAYERS") && atoi(getenv("SCNLAYERS")) > 0 && f % atoi(getenv("SCNLAYERS")) == 0)
			for (int k = 0; k < sc->objectCount; k++) {
				const SceneObject* o = sc->objects[k];
				if (o->kind != OBJ_AUTOSCROLL)
					continue;
				const AutoScroll* a = (const AutoScroll*)o;
				for (int i = 0; i < a->layerCount; i++) {
					const ScrollLayer* l = &a->layers[i];
					int n = 0;
					for (int j = 0; j < l->spriteCount; j++)
						n += l->sprites[j].active;
					printf("  f%d LAYER %s vis %s anim %s n %d", f, l->info->name, l->visible ? "True" : "False", l->animation, n);
					for (int j = 0; j < l->spriteCount; j++) {
						const ScrollSprite* sp = &l->sprites[j];
						if (sp->active)
							printf(" %s:%d@%.0f,%.0f", animatorName(&sp->anim), sp->anim.frame, floorf(sp->pos[0] - l->pos[0]),
							       floorf(sp->pos[1] - l->pos[1]));
					}
					printf("\n");
				}
			}

		// SCNACTIVE=<every n frames>: the names of all the active objects, sorted (as the oracle prints them)
		if (getenv("SCNACTIVE") && atoi(getenv("SCNACTIVE")) > 0 && f % atoi(getenv("SCNACTIVE")) == 0) {
			const char** names = malloc(sizeof(char*) * (sc->objectCount ? sc->objectCount : 1));
			int n = 0;
			for (int k = 0; k < sc->objectCount; k++)
				if (sc->objects[k]->active && sc->objects[k]->name)
					names[n++] = sc->objects[k]->name;
			qsort(names, n, sizeof(char*), cmpNames);
			printf("  f%d ACTIVE", f);
			for (int k = 0; k < n; k++)
				printf(" %s", names[k]);
			printf("\n");
			free(names);
		}

		// SCNPROJ=<frame>: the active projectiles for 30 frames from there (as the oracle's SCNFX prints them).
		if (getenv("SCNPROJ") && f >= atoi(getenv("SCNPROJ")) && f < atoi(getenv("SCNPROJ")) + 30)
			for (int k = 0; k < sc->objectCount; k++) {
				SceneObject* o = sc->objects[k];
				if (o->kind == OBJ_PROJECTILE && o->active)
					printf("  f%d PROJ %s st %d pos (%.3f %.3f %.3f) start %.3f back %d\n", f, o->name ? o->name : "?",
					       ((Character*)o)->state, o->pos.x, o->pos.y, o->pos.z, ((Projectile*)o)->throwStart.x,
					       ((Projectile*)o)->isComingBack);
				if ((o->kind == OBJ_PROJECTILE || o->kind == OBJ_BREAKABLE) && o->active) {
					const Character* pc = (const Character*)o;
					for (int b = 0; b < charAttackBoxCount(pc); b++) {
						Rect r = charAttackBox(pc, b);
						printf("  f%d   %s attack box (%d %d %d %d)\n", f, o->name ? o->name : "?", r.x, r.y, r.w, r.h);
					}
					if (o->kind == OBJ_BREAKABLE && o->visibleOnScreen)
						for (int b = 0; b < charVulnBoxCount(pc); b++) {
							Rect r = charVulnBox(pc, b, true);
							printf("  f%d   %s vuln box (%d %d %d %d)\n", f, o->name ? o->name : "?", r.x, r.y, r.w, r.h);
						}
				}
			}
		// SCNBLOCK=<name>: that camera block's state and wave whenever they change, with its wave content.
		if (getenv("SCNBLOCK"))
			for (int k = 0; k < sc->objectCount; k++) {
				SceneObject* o = sc->objects[k];
				if (o->kind != OBJ_CAMBLOCK || !o->name || strcmp(o->name, getenv("SCNBLOCK")) != 0)
					continue;
				const CamBlock* b = (const CamBlock*)o;
				static int lastSt = -9, lastWave = -9, lastCount = -9;
				if (getenv("SCNBLOCKF") && f == atoi(getenv("SCNBLOCKF")))
					for (int j = 0; j < b->contentCount; j++)
						printf("  f%d content %s active %d visible %d seen %d pos (%.2f %.2f %.2f) state %d\n", f,
						       b->content[j]->name ? b->content[j]->name : "?", b->content[j]->active,
						       b->content[j]->visibleOnScreen, b->content[j]->scrollEncountered, b->content[j]->pos.x,
						       b->content[j]->pos.y, b->content[j]->pos.z,
						       sceneHasBody(b->content[j]) ? ((Character*)b->content[j])->state : -1);
				if (b->state != lastSt || b->currentWaveIndex != lastWave || b->contentCount != lastCount) {
					printf("  f%d block %s active %d st %d wave %d content %d:", f, o->name, o->active, b->state,
					       b->currentWaveIndex, b->contentCount);
					for (int j = 0; j < b->contentCount; j++)
						printf(" %s(%d)", b->content[j]->name ? b->content[j]->name : "?", b->content[j]->active);
					printf("\n");
					lastSt = b->state, lastWave = b->currentWaveIndex, lastCount = b->contentCount;
				}
			}
		// SCNSTATES=1: the player's state changes (and freeze frames).
		static int lastState = -1;
		static int lastScore = -1; // (SCNSCOREWATCH=1: each change of the player's score, as the recorder prints it)
		if (playerLive && getenv("SCNSCOREWATCH") && pl.score != lastScore) {
			printf("score f%d %d -> %d\n", f, lastScore, pl.score);
			lastScore = pl.score;
		}
		if (playerLive && getenv("SCNSTATES") && (pl.c.state != lastState || sc->frozeThisFrame)) {
			printf("  f%d state %s%s\n", f, playerStateName(pl.c.state), sc->frozeThisFrame ? " (freeze frame)" : "");
			lastState = pl.c.state;
		}
		if (verbose && playerLive)
			printf("  f%d player pos (%.4f %.4f %.4f) spd (%.4f %.4f %.4f) max (%.4f %.4f %.4f) acc (%.4f %.4f %.4f) body %d mask %d disp %d\n",
			       f, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.obj.pos.z, pl.c.speed.x, pl.c.speed.y, pl.c.speed.z, pl.c.maxSpeed.x,
			       pl.c.maxSpeed.y, pl.c.maxSpeed.z, pl.c.accel.x, pl.c.accel.y, pl.c.accel.z, pl.c.bodyEnabled, pl.c.collisionMask,
			       pl.c.displacementEnabled);
		if (verbose && playerLive)
			printf("  f%d camera (%.4f %.4f) dest (%.4f %.4f) path %.7f (game %.7f) pathSpeed %.4f drag %.7f target (%.4f %.4f) speed (%.4f %.4f)\n", f,
			       cm->x, cm->y, cm->destX, cm->destY, cm->pathRatio, r->head[H_PATH], cm->pathSpeed, cm->dragRatio, cm->targetX,
			       cm->targetY, cm->speedX, cm->speedY);
		// Compare.
		gInCutscene = false;
		bool bad = !checkDrawCounts(f) || gRandomError;
		// The ported wave objects (hazards, spawners and the like): active when the game's are
		for (int k = 0; !survival && k < r->nwave; k++) {
			const float* w = r->wave + k * 3;
			int idx = (int)w[0];
			if (idx < 0 || idx >= gRoomObjects[room] || objs[gRoomFirst[room] + idx].kind == LVL_OBJ_OTHER)
				continue;
			SceneObject* o = sceneLevelObject(sc, idx);
			if (o && o->active != (w[1] != 0)) {
				printf("  frame %d: wave object #%d %s active game %d ours %d\n", f, idx, o->name ? o->name : "?", (int)w[1],
				       o->active);
				bad = true;
			}
		}
		if (survival && r->nextra >= X_COUNT) { // (the manager's and the run's state)
			int mti = gSurvInfo.waveRandom.mti; // (counted from the first row on, as the oracle does)
			if (gLastWaveMti >= 0)
				gWaveDraws += ((mti - gLastWaveMti) % 624 + 624) % 624;
			gLastWaveMti = mti;
			static const int kFadeState[4] = { 0, 3, 1, 2 }; // (ours FADER_* as the engine's FadeState: FadedIn, FadedOut, FadingIn, FadingOut)
			float ours[X_COUNT] = { gSurv.state, gSurvInfo.waveCount, gSurvInfo.arenaCount, gSurvInfo.crystalShardCount,
			                        gSurvInfo.crystalShardsRequired, gSurvInfo.level, gSurvInfo.activeModifier,
			                        gSurvInfo.currentDimension, kFadeState[gContextFade.state & 3], gSurvRun.loadingState, gSurv.timer,
			                        (float)gWaveDraws };
			for (int k = 0; k < X_COUNT; k++)
				if (ours[k] != r->extra[k]) {
					printf("  frame %d: survival %s game %.9g ours %.9g (state game %d ours %d)\n", f, kExtraColumns[k], r->extra[k],
					       ours[k], (int)r->extra[X_STATE], gSurv.state);
					bad = true;
					break;
				}
		}
		if (fabsf(cm->x - r->head[H_CAMX]) > 0 || fabsf(cm->y - r->head[H_CAMY]) > 0) {
			printf("  frame %d: camera game (%.4f, %.4f) ours (%.4f, %.4f)\n", f, r->head[H_CAMX], r->head[H_CAMY], cm->x, cm->y);
			bad = true;
		}
		for (int k = 0; k < r->nchars; k++) {
			const float* c = r->chars + k * C_COUNT;
			int idx = (int)c[C_INDEX];
			SceneObject* o = NULL;
			const char* bar = strchr(trace.types[(int)c[C_ID]], '|');
			// SCNGAMESTATES=<index>: that object's state changes in the game's trace (ported or not).
			if (getenv("SCNGAMESTATES") && atoi(getenv("SCNGAMESTATES")) == idx) {
				static int lastGameState = -1, lastGameAnim = -1;
				if ((int)c[C_STATE] != lastGameState || (int)c[C_ANIM] != lastGameAnim)
					printf("  f%d game #%d %s state %d anim %d pos (%.1f %.1f %.1f) hp %d\n", f, idx, trace.types[(int)c[C_ID]],
					       (int)c[C_STATE], (int)c[C_ANIM], c[C_X], c[C_Y], c[C_Z], (int)c[C_HP]);
				lastGameState = (int)c[C_STATE];
				lastGameAnim = (int)c[C_ANIM];
			}
			HtpChar* hc = htp ? htpCharFor(bar) : NULL;
			if (survival) {
				o = idx >= 0 && idx < sc->objectCount ? sc->objects[idx] : NULL;
				if (!o && c[C_ACTIVE]) {
					printf("  frame %d: %s #%d isn't in our scene's list (%d objects)\n", f, trace.types[(int)c[C_ID]], idx,
					       sc->objectCount);
					bad = true;
					continue;
				}
				if (o && c[C_ACTIVE] && strcmp(bar ? bar + 1 : "", o->name ? o->name : "") != 0 &&
				    !(o->kind == OBJ_PLAYER && playerForType(trace.types[(int)c[C_ID]]) >= 0)) {
					printf("  frame %d: game #%d is %s, ours %s\n", f, idx, trace.types[(int)c[C_ID]], o->name ? o->name : "?");
					bad = true;
					continue;
				}
			} else if (idx >= 0 && idx < gRoomObjects[room] && (objs[gRoomFirst[room] + idx].kind == LVL_OBJ_ENEMY ||
			                                            objs[gRoomFirst[room] + idx].kind == LVL_OBJ_BREAKABLE))
				o = sceneLevelObject(sc, idx);
			else if (hc) {
				if (!hc->spawned) {
					if (c[C_ACTIVE]) {
						printf("  frame %d: %s spawned in the game, not ours\n", f, trace.types[(int)c[C_ID]]);
						bad = true;
					}
					continue;
				}
				o = &hc->p.c.obj;
			} else if (playerForType(trace.types[(int)c[C_ID]]) >= 0 &&
			           idx == gPlayers[playerForType(trace.types[(int)c[C_ID]])].traceIndex &&
			           gPlayers[playerForType(trace.types[(int)c[C_ID]])].added)
				o = &gPlayers[playerForType(trace.types[(int)c[C_ID]])].p.c.obj;
			else if (bar && !strncmp(bar + 1, "POOLED_", 7)) {
				for (int k = nobj; k < nall && !o; k++)
					if (objs[k].kind == LVL_OBJ_ENEMY && !strcmp(objs[k].name, bar + 1))
						o = &enemyObjs[objs[k].data].c.obj;
					else if (objs[k].kind == LVL_OBJ_BREAKABLE && !strcmp(objs[k].name, bar + 1))
						o = &brkObjs[objs[k].data].c.obj;
				for (int pi = 0; pi < sc->poolCount && !o; pi++) // (a pool grown past its level's copies)
					for (int k = 0; k < sc->pools[pi].count && !o; k++) {
						SceneObject* po = sc->pools[pi].objects[k];
						if ((po->kind == OBJ_ENEMY || po->kind == OBJ_BREAKABLE) && po->name && !strcmp(po->name, bar + 1))
							o = po;
					}
				if (!o && playerForType(bar) < 0) {
					printf("  frame %d: %s isn't in the port's pools\n", f, trace.types[(int)c[C_ID]]);
					printf("FAIL at frame %d of %d\n", f, frames);
					return 1;
				}
			}
			if (!o || (o->kind != OBJ_ENEMY && o->kind != OBJ_PLAYER && o->kind != OBJ_BREAKABLE))
				continue;
			const Character* pc = (const Character*)o;
			float ours[C_COUNT] = { 0 };
			ours[C_ACTIVE] = o->active;
			ours[C_X] = o->pos.x, ours[C_Y] = o->pos.y, ours[C_Z] = o->pos.z;
			ours[C_SX] = pc->speed.x, ours[C_SY] = pc->speed.y, ours[C_SZ] = pc->speed.z;
			ours[C_STATE] = pc->state;
			ours[C_SPAWN] = o->kind == OBJ_ENEMY && enemyHasSpawnFSM((const Enemy*)o) ? ((const Enemy*)o)->spawnState : -1;
			ours[C_ANIM] = (float)pc->anim.anim;
			ours[C_FRAME] = (float)pc->anim.frame;
			ours[C_FLIP] = o->flipped;
			ours[C_HP] = (float)pc->hp;
			ours[C_ATTACK] = (float)pc->attackState;
			static const int checked[] = { C_ACTIVE, C_X, C_Y, C_Z, C_SX, C_SY, C_SZ, C_STATE, C_SPAWN, C_ANIM, C_FRAME, C_FLIP, C_HP, C_ATTACK };
			if (!c[C_ACTIVE] && !o->active)
				continue;
			// SCNWATCH=<index>: that object's state each frame, the game's and ours.
			if (getenv("SCNWATCH") && (atoi(getenv("SCNWATCH")) == idx || (!strcmp(getenv("SCNWATCH"), "all") && f >= maxFrames - 2)))
				printf("  f%d #%d game %s anim %d:%d flip %d pos (%.3f %.3f %.3f) spd (%.3f %.3f %.3f) hp %d | ours %s %s:%d flip %d pos (%.3f %.3f %.3f) spd (%.3f %.3f %.3f) hp %d\n",
				       f, idx, stateName(o, (int)c[C_STATE]), (int)c[C_ANIM], (int)c[C_FRAME], (int)c[C_FLIP], c[C_X], c[C_Y], c[C_Z],
				       c[C_SX], c[C_SY], c[C_SZ], (int)c[C_HP], stateName(o, pc->state), animatorName(&pc->anim), pc->anim.frame,
				       o->flipped, o->pos.x, o->pos.y, o->pos.z, pc->speed.x, pc->speed.y, pc->speed.z, pc->hp);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx)
				printf("      hits: current %s (%d) pending %s (%d) canBeHurt %d freeze %.4f ignore %.4f paused %d | delay game %.5f ours %.5f paused game %d frozen game %d\n",
				       pc->currentHit.valid && pc->currentHit.damage.attack ? pc->currentHit.damage.attack->name : "-", pc->currentHit.result,
				       pc->pendingHit.valid && pc->pendingHit.damage.attack ? pc->pendingHit.damage.attack->name : "-", pc->pendingHit.result,
				       pc->canBeHurt, pc->freezeTimer, pc->freezeIgnoreTimer, pc->anim.paused, c[C_DELAY], pc->anim.delay,
				       (int)c[C_PAUSED], (int)c[C_FROZEN]);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx)
				printf("      mask 0x%x boundary %d/%d noTiles %d box (%d %d %d %d)\n", pc->collisionMask, pc->collideWithBoundaryX,
				       pc->collideWithBoundaryY, pc->collideWithNoTiles, pc->box.x, pc->box.y, pc->box.w, pc->box.h);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx)
				printf("      attack %s invulnerable %d onGround %d grabbable %d body %d passive (%.1f %.1f) affected %d\n",
				       pc->currentAttack ? pc->currentAttack->name : "-", pc->isInvulnerable, charIsOnGround(pc),
				       charCanCurrentlyBeGrabbed(pc), pc->bodyEnabled, pc->passiveSpeed.x, pc->passiveSpeed.y,
				       pc->affectedByPassiveSpeed);
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx && o->kind == OBJ_ENEMY) {
				const Enemy* we = (const Enemy*)o;
				const CombatRingSlot* sl = we->slot;
				printf("      seek %d (%.3f %.3f) slot %s type %d dir %.0f target %s\n", we->hasSeekDestination,
				       we->seekDestination[0], we->seekDestination[1], sl ? "yes" : "no", sl ? sl->type : -1, sl ? sl->dirX : 0.0f,
				       we->target ? we->target->c.obj.name : "-");
				if (we->target) {
					const CombatRing* rg = &we->target->ring;
					printf("      ring bounds (%d %d %d %d):", rg->combatBounds.x, rg->combatBounds.y, rg->combatBounds.w, rg->combatBounds.h);
					for (int k = 0; k < 7; k++)
						printf(" [%d %s%s]", k, rg->slots[k].occupant ? rg->slots[k].occupant->c.obj.name : "-",
						       sl == &rg->slots[k] ? "*" : "");
					printf("\n      slots:");
					for (int k = 0; k < 7; k++) {
						Vec3 sp = slotPosition(&rg->slots[k], sc, we);
						printf(" [%d (%.1f %.1f %.1f) %s]", k, sp.x, sp.y, sp.z,
						       slotIsBlockedFor(&rg->slots[k], sc, we) ? "blocked" : "ok");
					}
					printf("\n");
				}
			}
			if (getenv("SCNWATCH") && atoi(getenv("SCNWATCH")) == idx && o->kind == OBJ_PLAYER)
				printf("      underlay %s:%d visible %d paused %d delay %.4f\n", animatorName(&((Player*)o)->underlay),
				       ((Player*)o)->underlay.frame, ((Player*)o)->underlayVisible, ((Player*)o)->underlay.paused,
				       ((Player*)o)->underlay.delay);
			for (unsigned j = 0; j < sizeof(checked) / sizeof(checked[0]); j++) {
				int col = checked[j];
				if (ours[col] != c[col]) {
					printf("  frame %d: %s #%d %s game %.9g ours %.9g (state game %s/%d ours %s/%d, anim game %d:%d ours %s:%d)\n", f,
					       trace.types[(int)c[C_ID]], idx, kCharColumns[col], c[col], ours[col], stateName(o, (int)c[C_STATE]),
					       (int)c[C_SPAWN], stateName(o, pc->state), (int)ours[C_SPAWN], (int)c[C_ANIM], (int)c[C_FRAME],
					       animatorName(&pc->anim), pc->anim.frame);
					if (col == C_ANIM && pc->anim.set && c[C_ANIM] >= 0 && c[C_ANIM] < pc->anim.set->hdr->animCount)
						printf("    (game anim %d is %s in our set)\n", (int)c[C_ANIM], animString(pc->anim.set, pc->anim.set->anims[(int)c[C_ANIM]].name));
					bad = true;
					if (!verbose)
						break;
				}
			}
		}
		if (bad) {
			printf("FAIL at frame %d of %d\n", f, frames);
			return 1;
		}
		if (f == snapAt) {
			snapWrite(f, room, playerLive, cameraTargetedBy, survival, lvlPath, stgPath);
			if (getenv("SCNSNAPEXIT") && atoi(getenv("SCNSNAPEXIT")))
				return 0;
		}
	}
	if (sc->levelCompleted)
		printf("stats: hits %d streak %d kos %d score %d lives %d\n", pl.totalHitCount, pl.longestStreak,
		       pl.enemiesDefeated, pl.score, pl.lifeCount); // (P1's, as the oracle's line)
	printf("ok: %d frames exact\n", frames);
	return 0;
}

static const AnimSet* loadSetForCutscene(const char* path) { return loadSet(gRomfs, path); }
