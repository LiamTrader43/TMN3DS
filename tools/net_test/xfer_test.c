// netxfer.c's transfer, sender and receiver in one process over a fake link that loses, repeats, delays and reorders
// packets (and goes dead for a while): every byte must arrive as it was sent, and both sides must say it's done.
// Run: tools/net_test/run.sh
#include "../../source/netxfer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FLIGHT 8192
typedef struct {
	double  at;
	int     to;
	size_t  size;
	uint8_t data[1500];
} Flight;
static Flight   gFlight[MAX_FLIGHT];
static int      gFlightCount;
static double   gNow;
static uint32_t gSeed = 777;
static double   gDrop, gDup, gLatMin, gLatMax, gDeadFrom = -1, gDeadTo = -1;
static int      gPerFrame; // (the sender's packets a frame: a 3DS's send queue's ~12)

static double rnd(void)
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
	int best = -1;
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

static uint8_t* gSource;
static uint8_t* gDest;
static int      gReads;

static size_t readSource(void* ctx, size_t at, void* out, size_t n)
{
	(void)ctx;
	memcpy(out, gSource + at, n);
	gReads++;
	return n;
}

static bool writeDest(void* ctx, size_t at, const void* data, size_t n)
{
	(void)ctx;
	memcpy(gDest + at, data, n);
	return true;
}

typedef struct {
	const char* name;
	size_t      size;
	double      drop, dup, latMin, latMax, deadFrom, deadTo;
} Case;

static bool run(const Case* k)
{
	gFlightCount = 0;
	gNow = 0;
	gDrop = k->drop, gDup = k->dup, gLatMin = k->latMin, gLatMax = k->latMax;
	gDeadFrom = k->deadFrom, gDeadTo = k->deadTo;
	gPerFrame = 12;
	gSource = malloc(k->size + 1);
	gDest = calloc(1, k->size + 1);
	uint32_t s = 99;
	for (size_t i = 0; i < k->size; i++) {
		s = s * 1103515245u + 12345u;
		gSource[i] = (uint8_t)(s >> 16);
	}
	Ctx c0 = { 0 }, c1 = { 1 };
	NetLink l0 = { &c0, linkSend, linkRecv }, l1 = { &c1, linkSend, linkRecv };
	NetXfer tx, rx;
	netXferStartSend(&tx, &l0, 42, k->size, readSource, NULL);
	netXferStartRecv(&rx, &l1, 42, k->size, writeDest, NULL);
	int frames = 0;
	uint8_t buf[1500];
	for (; frames < 60 * 120 && !(netXferDone(&tx) && netXferDone(&rx)); frames++) {
		gNow = frames * (1000.0 / 60);
		size_t n;
		while ((n = linkRecv(&c1, buf, sizeof(buf))) > 0)
			netXferTake(&rx, buf, n, (uint32_t)gNow);
		while ((n = linkRecv(&c0, buf, sizeof(buf))) > 0)
			netXferTake(&tx, buf, n, (uint32_t)gNow);
		netXferPump(&tx, (uint32_t)gNow, gPerFrame);
		netXferPump(&rx, (uint32_t)gNow, 0);
	}
	bool same = !memcmp(gSource, gDest, k->size);
	bool ok = netXferDone(&tx) && netXferDone(&rx) && same;
	printf("%-36s %s: %.2f s (%u pieces sent, %u again, %u duplicates in)\n", k->name, ok ? "ok" : "FAIL", frames / 60.0,
	       tx.sent, tx.resent, rx.dupes);
	netXferFree(&tx);
	netXferFree(&rx);
	free(gSource);
	free(gDest);
	return ok;
}

int main(void)
{
	static const Case cases[] = {
		{ "3.5 MB, clean", 3500000, 0, 0, 2, 6, -1, -1 },
		{ "3.5 MB, 2% lost", 3500000, 0.02, 0, 2, 6, -1, -1 },
		{ "3.5 MB, 20% lost, repeats, reordered", 3500000, 0.20, 0.05, 1, 60, -1, -1 },
		{ "3.5 MB, dead 1-4 s", 3500000, 0.02, 0, 2, 6, 1000, 4000 },
		{ "nothing", 0, 0.1, 0, 2, 6, -1, -1 },
		{ "one byte, half lost", 1, 0.5, 0, 2, 6, -1, -1 },
		{ "one piece and a byte", NETXFER_CHUNK + 1, 0.3, 0.1, 2, 20, -1, -1 },
		{ "20 KB, 10% lost", 20000, 0.1, 0.02, 2, 10, -1, -1 },
	};
	int bad = 0;
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		bad += !run(&cases[i]);
	printf(bad ? "%d FAILED\n" : "all passed\n", bad);
	return bad != 0;
}
