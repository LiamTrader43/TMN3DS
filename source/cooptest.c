// The co-op self-test build (make COOP_SELFTEST=<frames>): see cooptest.h
#include "cooptest.h"
#ifdef COOP_SELFTEST
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "data.h"
#include "frontend.h"
#include "netplay.h"
#include "playlog.h"
#include "viewers.h"

extern bool gGrabEscapeMash, gAutoBackAttack;
extern int  gSprintOnAnalogFlickOverride;

static uint32_t nowMs(void) { return (uint32_t)osGetTime(); }

// The loopback: an in-memory 3DS in the game.
// Its player copies this 3DS's LOOP_LAG frames (half a second) late. Every packet this 3DS sends, it reads at once and
// answers with its own frame's, as the other 3DS would.
#define LOOP_LAG   30
#define LOOP_QUEUE 16
typedef struct {
	uint8_t data[LOOP_QUEUE][512];
	size_t  size[LOOP_QUEUE];
	int     head, count;
} LoopQueue;
static struct {
	Netplay   peer;
	LoopQueue toUs, toPeer;
	bool      started;
	int       local; // (this 3DS's player: the loopback's is the other)
} gLoop;

static void queuePut(LoopQueue* q, const void* d, size_t n)
{
	if (n > sizeof(q->data[0]))
		return;
	if (q->count == LOOP_QUEUE) { // (full: the oldest lost, as a radio's would be)
		q->head = (q->head + 1) % LOOP_QUEUE;
		q->count--;
	}
	int i = (q->head + q->count) % LOOP_QUEUE;
	memcpy(q->data[i], d, n);
	q->size[i] = n;
	q->count++;
}

static size_t queueGet(LoopQueue* q, void* buf, size_t n)
{
	if (!q->count)
		return 0;
	size_t s = q->size[q->head] < n ? q->size[q->head] : n;
	memcpy(buf, q->data[q->head], s);
	q->head = (q->head + 1) % LOOP_QUEUE;
	q->count--;
	return s;
}

static void peerSend(void* ctx, const void* d, size_t n) { (void)ctx; queuePut(&gLoop.toUs, d, n); }
static size_t peerRecv(void* ctx, void* buf, size_t n) { (void)ctx; return queueGet(&gLoop.toPeer, buf, n); }
static size_t loopRecv(void* ctx, void* buf, size_t n) { (void)ctx; return queueGet(&gLoop.toUs, buf, n); }

static void loopSend(void* ctx, const void* d, size_t n)
{
	(void)ctx;
	uint32_t magic = 0, session = 0;
	if (n >= 12) {
		memcpy(&magic, d, 4);
		memcpy(&session, (const uint8_t*)d + 8, 4);
	}
	// (a packet of the game's next stage load: the peer's lockstep starts it too)
	if (magic == 0x504E4D54u && (!gLoop.started || session != gLoop.peer.session)) {
		NetLink link = { NULL, peerSend, peerRecv };
		netplayStart(&gLoop.peer, &link, session, 1 - gLoop.local, 2, nowMs());
		gLoop.toPeer.count = 0;
		gLoop.started = true;
	}
	queuePut(&gLoop.toPeer, d, n);
	if (!gLoop.started)
		return;
	Netplay* p = &gLoop.peer;
	if (netplayWantsLocal(p)) { // (its player: player 1's input LOOP_LAG frames before; the self-test's guest run: P1's)
		uint32_t f = p->have[p->local];
		NetInput in = { 0 };
		if (p->local == 0)
			in = coopSelftestInput(f);
		else if (f >= LOOP_LAG + NET_INPUT_DELAY && f - LOOP_LAG < p->have[0])
			in = p->in[0][(f - LOOP_LAG) % NET_RING];
		netplayAddLocal(p, &in);
	}
	netplayPump(p, nowMs());
	while (netplayReady(p)) {
		NetInput t[NET_MAX_PLAYERS];
		netplayTake(p, t);
	}
}

// A co-op game against the loopback, this 3DS player `local` + 1
static GameCoop runSolo(C3D_RenderTarget* top, int stage, const char* p1, const char* p2, int difficulty, uint32_t seed,
                        int local)
{
	memset(&gLoop, 0, sizeof(gLoop));
	gLoop.local = local;
	GameCoop coop = { .players = 2, .local = local, .stage = stage, .difficulty = difficulty, .seed = seed };
	snprintf(coop.animProject[0], sizeof(coop.animProject[0]), "%s", p1);
	snprintf(coop.animProject[1], sizeof(coop.animProject[1]), "%s", p2);
	coop.palette[0] = coop.palette[1] = 1;
	coop.controls[0] = coop.controls[1] = (PlayerControls){ gGrabEscapeMash, gAutoBackAttack, gSprintOnAnalogFlickOverride > 0 };
	coop.disableShake = !frontendShakingEnabled();
	coop.link = (NetLink){ NULL, loopSend, loopRecv };
	gameRun(top, NULL, 0, 0, NULL, &coop);
	return coop;
}

void coopSelfTest(C3D_RenderTarget* top)
{
	int stage = 1, difficulty = 1, guest = 0;
	char p1[24] = "Leo", p2[24] = "Raphael";
	FILE* f = fopen(TMN_DATA_ROOT "demo/coop_selftest.cfg", "r");
	if (f) {
		if (fscanf(f, "%d %23s %23s %d %d", &stage, p1, p2, &difficulty, &guest) < 1)
			stage = 1;
		fclose(f);
	}
	GameCoop c = runSolo(top, stage, p1, p2, difficulty, 1234, guest ? 1 : 0);
	playlogNote("coop selftest: over: %d (desync frame %lld)", c.ended, (long long)c.desyncFrame);
	playlogFlush();
}
#endif
