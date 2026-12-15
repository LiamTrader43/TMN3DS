// netplay.c's lockstep, two consoles in one process over a fake link that loses, repeats, delays and reorders packets
// (and goes dead for a while): both must tick the same inputs for every frame, each player's as that console read them,
// with the fingerprints catching a desync and a leaving console noticed. Run: tools/net_test/run.sh
#include "../../source/netplay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- The fake link: packets in flight, each with when it arrives ----
#define MAX_FLIGHT 4096
typedef struct {
	double  at;
	int     to;
	size_t  size;
	uint8_t data[1500];
} Flight;
static Flight gFlight[MAX_FLIGHT];
static int    gFlightCount;
static double gNow;
static uint32_t gSeed = 12345;
static double gDrop, gDup, gLatMin, gLatMax, gDeadFrom = -1, gDeadTo = -1;

static double rnd(void) // [0, 1)
{
	gSeed = gSeed * 1664525u + 1013904223u;
	return (gSeed >> 8) / 16777216.0;
}

typedef struct { int self; } Ctx;

static void linkSend(void* ctx, const void* data, size_t size)
{
	int to = 1 - ((Ctx*)ctx)->self;
	if (gNow >= gDeadFrom && gNow < gDeadTo)
		return;
	int copies = rnd() < gDrop ? 0 : rnd() < gDup ? 2 : 1;
	for (int c = 0; c < copies && gFlightCount < MAX_FLIGHT; c++) {
		Flight* f = &gFlight[gFlightCount++];
		f->at = gNow + gLatMin + rnd() * (gLatMax - gLatMin);
		f->to = to;
		f->size = size;
		memcpy(f->data, data, size);
	}
}

static size_t linkRecv(void* ctx, void* buf, size_t size)
{
	int self = ((Ctx*)ctx)->self;
	int best = -1; // (the earliest arrived: arrival order, which isn't sending order)
	for (int i = 0; i < gFlightCount; i++)
		if (gFlight[i].to == self && gFlight[i].at <= gNow && (best < 0 || gFlight[i].at < gFlight[best].at))
			best = i;
	if (best < 0)
		return 0;
	size_t n = gFlight[best].size < size ? gFlight[best].size : size;
	memcpy(buf, gFlight[best].data, n);
	gFlight[best] = gFlight[--gFlightCount];
	return n;
}

// ---- A console: its own input, its ticks' inputs and the game it'd be (a hash of them) ----
#define MAX_FRAMES 8000
typedef struct {
	Ctx      ctx;
	Netplay  np;
	double   frameMs, next;
	uint32_t rng;
	NetInput local[MAX_FRAMES + 64]; // (what it read, by the frame it's for)
	NetInput ticked[MAX_FRAMES][NET_MAX_PLAYERS];
	uint32_t hash[MAX_FRAMES];
	uint32_t h;
	int      stalls, ticks;
	int      breakAt; // (a frame its game goes off at: a desync; -1 none)
	bool     quitAt3s, sawQuit;
	int      droppedAt; // (the frame the other player's out from, once it left; -1 still in)
} Console;

static NetInput readInput(Console* c)
{
	c->rng = c->rng * 1103515245u + 12345u;
	NetInput in = { (c->rng >> 4) & 0x0FFF, (c->rng >> 16) & 0x0F00, (int16_t)((c->rng >> 3) % 311 - 155),
		            (int16_t)((c->rng >> 11) % 311 - 155) };
	return in;
}

static uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }

static void consoleFrame(Console* c)
{
	if (netplayWantsLocal(&c->np)) {
		uint32_t f = c->np.have[c->np.local];
		c->local[f] = readInput(c);
		netplayAddLocal(&c->np, &c->local[f]);
	}
	netplayPump(&c->np, (uint32_t)gNow);
	// The other one gone (said so, or silent 8 s): the game goes on without it (as game.c's coopStep does)
	uint32_t gone = netplayQuitters(&c->np) | netplaySilent(&c->np, 8000);
	if (netplayPeerQuit(&c->np))
		c->sawQuit = true;
	for (int p = 0; p < NET_MAX_PLAYERS; p++)
		if (gone & (1u << p)) {
			netplayDrop(&c->np, p, UINT32_MAX);
			c->droppedAt = (int)c->np.until[p];
		}
	if (!netplayReady(&c->np)) {
		c->stalls++;
		return;
	}
	uint32_t f = c->np.frame;
	NetInput in[NET_MAX_PLAYERS];
	netplayTake(&c->np, in);
	if (f >= MAX_FRAMES)
		return;
	memcpy(c->ticked[f], in, sizeof(in));
	for (int p = 0; p < NET_MAX_PLAYERS; p++) {
		c->h = mix(c->h, in[p].held);
		c->h = mix(c->h, in[p].down);
		c->h = mix(c->h, (uint16_t)in[p].cx | (uint32_t)(uint16_t)in[p].cy << 16);
	}
	if (c->breakAt >= 0 && (int)f == c->breakAt)
		c->h ^= 0xDEAD; // (its game goes another way from here)
	c->hash[f] = c->h;
	c->ticks = (int)f + 1;
	if (f % NET_PRINT_EVERY == 0)
		netplayPrint(&c->np, f, c->h);
}

typedef struct {
	const char* name;
	double drop, dup, latMin, latMax, deadFrom, deadTo, msA, msB;
	int breakB, seconds;
	bool quitA;
	int minFrames; // (the frames both must get to; 0: not checked)
	bool silentA;  // (console 1 just stops at 3 s, saying nothing)
	bool sessionA; // (console 1 quits from the next session: a load ahead of console 2)
	int minFramesB; // (the frames console 2 must get to on its own; 0: not checked)
} Case;

static int runCase(const Case* k)
{
	static Console con[2];
	memset(con, 0, sizeof(con));
	gFlightCount = 0;
	gNow = 0;
	gDrop = k->drop;
	gDup = k->dup;
	gLatMin = k->latMin;
	gLatMax = k->latMax;
	gDeadFrom = k->deadFrom;
	gDeadTo = k->deadTo;
	for (int i = 0; i < 2; i++) {
		Console* c = &con[i];
		c->ctx.self = i;
		c->frameMs = i ? k->msB : k->msA;
		c->next = i * 3.7; // (not in step)
		c->rng = 777u + 1000u * (uint32_t)i;
		c->h = 2166136261u;
		c->breakAt = i == 1 ? k->breakB : -1;
		c->droppedAt = -1;
		NetLink link = { &c->ctx, linkSend, linkRecv };
		netplaySetGame(&c->np, 0xC0FFEEu);
		netplayStart(&c->np, &link, 42, i, 2, 0);
	}
	double end = k->seconds * 1000.0;
	bool quitSent = false;
	while (gNow < end) {
		Console* c = con[0].next <= con[1].next ? &con[0] : &con[1];
		gNow = c->next;
		c->next += c->frameMs;
		if ((k->quitA || k->silentA) && c == &con[0] && gNow >= 3000) {
			if (!quitSent && k->sessionA) { // (on to its next load, then out from there)
				NetLink link = c->np.link;
				netplayStart(&c->np, &link, 43, 0, 2, (uint32_t)gNow);
			}
			if (!quitSent && k->quitA)
				netplaySendQuit(&c->np);
			quitSent = true;
			continue; // (it's gone)
		}
		consoleFrame(c);
	}
	// Both ticked the same inputs for every frame both got to; each player's are what that console read
	int both = con[0].ticks < con[1].ticks ? con[0].ticks : con[1].ticks;
	int bad = 0;
	for (int f = 0; f < both && bad < 5; f++) {
		if (memcmp(con[0].ticked[f], con[1].ticked[f], sizeof(con[0].ticked[f]))) {
			printf("  frame %d: the consoles ticked different inputs\n", f);
			bad++;
		}
		for (int p = 0; p < 2; p++) {
			NetInput want = f < NET_INPUT_DELAY ? (NetInput){ 0 } : con[p].local[f];
			if (memcmp(&con[0].ticked[f][p], &want, sizeof(want))) {
				printf("  frame %d: player %d's input isn't what its console read\n", f, p + 1);
				bad++;
			}
		}
	}
	int64_t wantDesync = k->breakB >= 0 ? (k->breakB + NET_PRINT_EVERY - 1) / NET_PRINT_EVERY * NET_PRINT_EVERY : -1;
	bool leaves = k->quitA || k->silentA;
	for (int i = 0; i < 2; i++)
		if (!leaves && con[i].np.desyncFrame != wantDesync) {
			printf("  console %d: desync at %lld, want %lld\n", i + 1, (long long)con[i].np.desyncFrame,
			       (long long)wantDesync);
			bad++;
		}
	if (k->quitA && con[1].np.quitDesync) {
		printf("  a plain quit taken for a desync's\n");
		bad++;
	}
	if (k->quitA && !con[1].sawQuit) {
		printf("  console 2 didn't see console 1 leave\n");
		bad++;
	}
	if (k->minFrames && both < k->minFrames) {
		printf("  only %d frames ticked\n", both);
		bad++;
	}
	// The one left: on alone, with every input console 1 sent before it went, then empty ones for it
	if (leaves) {
		if (con[1].droppedAt < 0) {
			printf("  console 2 never let console 1 go\n");
			bad++;
		} else if (con[1].droppedAt < con[0].ticks) {
			printf("  console 2 let console 1 go at frame %d, before its last (%d)\n", con[1].droppedAt, con[0].ticks);
			bad++;
		}
		for (int f = con[1].droppedAt; f >= 0 && f < con[1].ticks && bad < 5; f++)
			if (con[1].ticked[f][0].held || con[1].ticked[f][0].down || con[1].ticked[f][0].cx || con[1].ticked[f][0].cy) {
				printf("  frame %d: console 1's input after it left\n", f);
				bad++;
			}
		if (k->minFramesB && con[1].ticks < k->minFramesB) {
			printf("  console 2 went on only to frame %d\n", con[1].ticks);
			bad++;
		}
	}
	printf("%-34s %s: %d frames, stalls %d / %d, packets in %u / %u, silent %u ms\n", k->name, bad ? "FAIL" : "ok", both,
	       con[0].stalls, con[1].stalls, con[0].np.packetsIn, con[1].np.packetsIn, netplaySilentMs(&con[1].np));
	return bad != 0;
}

int main(void)
{
	static const Case kCases[] = {
		{ "clean link", 0, 0, 2, 4, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 60, false, 3595 },
		{ "lossy (30% lost, 10% twice)", 0.3, 0.1, 1, 30, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 60, false, 3000 },
		{ "very lossy (60% lost, jitter 80)", 0.6, 0.1, 1, 80, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 60, false, 1000 },
		{ "dead for 2 s", 0.05, 0, 2, 10, 3000, 5000, 1000.0 / 60, 1000.0 / 60, -1, 30, false, 1650 },
		{ "slower console (59.5 Hz)", 0.1, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 59.5, -1, 60, false, 3500 },
		{ "desync at frame 1234", 0.1, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 60, 1234, 60, false, 3500 },
		{ "desync at frame 600", 0.1, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 60, 600, 60, false, 3500 },
		{ "console 1 leaves at 3 s", 0.2, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 10, true, 0, false, false, 580 },
		{ "console 1 leaves from its next load", 0.2, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 10, true, 0, false,
		  true, 580 },
		{ "console 1 goes silent at 3 s", 0.2, 0, 2, 10, -1, -1, 1000.0 / 60, 1000.0 / 60, -1, 20, false, 0, true, false,
		  580 },
	};
	int failed = 0;
	for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
		failed += runCase(&kCases[i]);
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed != 0;
}
