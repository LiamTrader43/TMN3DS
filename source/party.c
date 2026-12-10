#include "party.h"
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "crash.h"
#include "netlink.h"
#include "playlog.h"

#define PARTY_MAGIC    0x4C4E4D54u       // "TMNL"
#define COOP_BUILD     TMN_VERSION " c5" // (raised when what the 3DSes send each other, or the game they play in step, changes)
#define MSG_STATE      1                 // a member's panel, sent every update
#define MSG_START      2                 // the host's game: every member starts it
#define MSG_KICK       3                 // the host's: leave the party
#define MSG_LEAVING    4                 // a member's leaving
#define SILENT_MS      5000              // (the other 3DS gone, nothing heard for this long)
#define FIRST_MS       10000             // (joined, or joined by one: this long for its first news)
#define START_WAIT_MS  3000              // (the host waits this long for the other to answer its start)
#define BEACON_EVERY   30                // updates between the beacon's changes
#define KICK_UPDATES   20                // (a kicked guest's told for this many updates, then put out)
#define LEAVE_WAIT_NS  80000000LL        // (the last packets' time to go out before the network's left)
#define NO_HERO        0xFF

typedef struct {
	uint32_t magic;
	uint8_t  kind, player, ready, difficulty;
	uint8_t  hero, selected, palette, shake;
	uint32_t build, dataHash;       // (both 3DSes' must be the same)
	uint32_t startGen, seed;        // a start's number and the game's seed; a state's: the start it's answered
	uint8_t  heroes[PARTY_MAX], palettes[PARTY_MAX]; // (a start: every player's, as the host has them)
	PlayerControls own;             // (this 3DS's control options)
	PlayerControls controls[PARTY_MAX]; // (a start: every player's)
	char     name[PARTY_NAME];
} PartyMsg;

// What the host's beacon says of its party (NETLINK_APPDATA bytes at most)
typedef struct {
	uint32_t magic, build, dataHash;
	uint8_t  difficulty, members, playing, pad;
	uint8_t  hero[PARTY_MAX], palette[PARTY_MAX];
} PartyBeacon;
_Static_assert(sizeof(PartyBeacon) <= NETLINK_APPDATA, "PartyBeacon must fit the beacon");

enum { JOB_NONE, JOB_CREATE, JOB_SEARCH, JOB_JOIN, JOB_CLOSE };

static struct {
	// The wireless's thread: one job at a time, given by the main thread while it's idle (jobDone: its result's to take)
	Thread        thread;
	LightEvent    wake;
	volatile bool quit, busy, jobDone;
	volatile int  job;
	bool          jobOk;
	int           joinIndex;
	PartyBeacon   beacon;      // (JOB_CREATE's; then the one last sent)
	NetFound      raw[PARTY_MAX_FOUND];
	int           rawCount;
	char          ownName[PARTY_NAME];
	// The main thread's
	int           next;        // the job to give once the thread's idle
	int           state, note;
	bool          wirelessOn;  // (a job's turned it on: to be turned off)
	bool          host, searching, starting, started;
	uint32_t      dataHash, build;
	int           difficulty;
	PartyFound    found[PARTY_MAX_FOUND];
	int           foundCount;
	PartyMember   members[PARTY_MAX];
	PlayerControls own, theirs;
	uint32_t      heardMs, startMs, startGen;
	int           others;      // (the host's: the 3DSes in its network, as last seen)
	int           kicking;     // (the host's: the updates left of KICK_UPDATES)
	PartyMsg      startMsg;
	PartyGame     game;
	int           beaconIn;
} P = { .host = true, .members = { { .selected = -1, .palette = 1 }, { .selected = -1, .palette = 1 } } };

GameCoop gPartyCoop;

static uint32_t nowMs(void) { return (uint32_t)osGetTime(); }

static uint32_t buildHash(void)
{
	uint32_t h = 2166136261u;
	for (const char* p = COOP_BUILD; *p; p++)
		h = (h ^ (uint8_t)*p) * 16777619u;
	return h;
}

static int other(void) { return P.host ? 1 : 0; }

// ---- The wireless's thread ----

static void worker(void* arg)
{
	(void)arg;
	crashCatch("party");
	while (!P.quit) {
		LightEvent_Wait(&P.wake);
		int job = P.job;
		if (job == JOB_NONE)
			continue;
		bool ok = false;
		switch (job) {
		case JOB_CREATE:
			ok = netlinkInit() && netlinkHost(&P.beacon, sizeof(P.beacon));
			if (ok)
				netlinkOwnName(P.ownName, sizeof(P.ownName));
			break;
		case JOB_SEARCH:
			ok = netlinkInit();
			P.rawCount = ok ? netlinkScan(P.raw, PARTY_MAX_FOUND) : 0;
			break;
		case JOB_JOIN:
			ok = netlinkInit() && netlinkJoin(P.joinIndex);
			if (ok)
				netlinkOwnName(P.ownName, sizeof(P.ownName));
			break;
		case JOB_CLOSE:
			svcSleepThread(LEAVE_WAIT_NS);
			netlinkExit();
			ok = true;
			break;
		}
		P.jobOk = ok;
		P.job = JOB_NONE;
		__dmb();
		P.jobDone = true;
	}
}

// The next job given to the thread, if it's idle (started the first time one's wanted)
static void giveJob(void)
{
	if (P.next == JOB_NONE || P.busy)
		return;
	if (!P.thread) {
		LightEvent_Init(&P.wake, RESET_ONESHOT);
		s32 prio = 0x30;
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		P.quit = false;
		P.thread = threadCreate(worker, NULL, 32 * 1024, prio + 1, -2, false);
		if (!P.thread) {
			P.next = JOB_NONE;
			P.state = PARTY_OFFLINE;
			P.searching = false;
			P.note = PARTY_NOTE_WIRELESS;
			return;
		}
	}
	P.busy = true;
	P.jobDone = false;
	P.job = P.next;
	P.next = JOB_NONE;
	P.wirelessOn = P.job != JOB_CLOSE;
	aptSetSleepAllowed(!P.wirelessOn); // (a closed lid would leave the other 3DS waiting)
	__dmb();
	LightEvent_Signal(&P.wake);
}

static void wantJob(int job)
{
	P.next = job;
	giveJob();
}

// ---- The party ----

static void clearMember(int k)
{
	memset(&P.members[k], 0, sizeof(P.members[k]));
	P.members[k].selected = -1;
	P.members[k].palette = 1;
}

// Our player's panel moves with it: player 0 alone or hosting, 1 as a guest
static void setHost(bool host)
{
	if (host == P.host)
		return;
	PartyMember own = P.members[P.host ? 0 : 1];
	clearMember(0);
	clearMember(1);
	P.host = host;
	P.members[host ? 0 : 1] = own;
}

static void offline(int note)
{
	P.state = PARTY_OFFLINE;
	P.starting = P.started = P.searching = false;
	setHost(true);
	clearMember(1);
	if (note != PARTY_NOTE_NONE)
		P.note = note;
	if (P.wirelessOn || P.busy)
		wantJob(JOB_CLOSE);
	else
		P.next = JOB_NONE;
}

void partySetData(uint32_t hash)
{
	P.dataHash = hash;
	P.build = buildHash();
}

int partyState(void) { return P.state; }
bool partyIsHost(void) { return P.host; }
int partyLocal(void) { return P.host ? 0 : 1; }
int partyCount(void) { return P.state == PARTY_ONLINE && P.members[other()].here ? 2 : 1; }
const PartyMember* partyMember(int player) { return &P.members[player]; }
int partyDifficulty(void) { return P.difficulty; }

static PartyBeacon beaconNow(bool playing)
{
	PartyBeacon b = { PARTY_MAGIC, P.build, P.dataHash, (uint8_t)P.difficulty, (uint8_t)partyCount(), playing, 0, { 0 }, { 0 } };
	for (int k = 0; k < PARTY_MAX; k++) {
		const PartyMember* m = &P.members[k];
		b.hero[k] = (k == 0 || m->here) && m->selected >= 0 ? (uint8_t)m->selected : NO_HERO;
		b.palette[k] = (uint8_t)m->palette;
	}
	return b;
}

void partyCreate(int difficulty)
{
	if (P.state != PARTY_OFFLINE)
		return;
	setHost(true);
	clearMember(1);
	P.searching = false;
	P.difficulty = difficulty;
	P.state = PARTY_CREATING;
	P.starting = P.started = false;
	if (!P.busy) // (else as the job's given: the thread may still be reading the last one's)
		P.beacon = beaconNow(false);
	wantJob(JOB_CREATE);
}

void partySearch(void)
{
	if (P.state != PARTY_OFFLINE || P.searching)
		return;
	P.searching = true;
	P.foundCount = 0;
	wantJob(JOB_SEARCH);
}

bool partySearching(void) { return P.searching; }
int partyFoundCount(void) { return P.foundCount; }
const PartyFound* partyFoundAt(int i) { return &P.found[i]; }

void partySearchEnd(void)
{
	P.searching = false;
	P.foundCount = 0;
	if (P.state == PARTY_OFFLINE && (P.wirelessOn || P.busy))
		wantJob(JOB_CLOSE);
}

bool partyJoin(int i)
{
	if (P.state != PARTY_OFFLINE || P.searching || P.busy || i < 0 || i >= P.foundCount)
		return false;
	const PartyFound* f = &P.found[i];
	if (!f->same || f->playing || f->members >= PARTY_MAX) {
		P.note = !f->same ? PARTY_NOTE_VERSION : PARTY_NOTE_FULL;
		return false;
	}
	P.joinIndex = i; // (the found ones are the last scan's, in its order)
	P.difficulty = f->difficulty;
	P.starting = P.started = false;
	P.state = PARTY_JOINING;
	setHost(false);
	clearMember(0);
	clearMember(1); // (nothing picked yet there: the second panel's first hero until its character select says)
	P.members[1].here = true;
	P.members[1].hero = 1;
	wantJob(JOB_JOIN);
	return true;
}

static void fillMsg(PartyMsg* m, int kind)
{
	const PartyMember* own = &P.members[partyLocal()];
	memset(m, 0, sizeof(*m));
	m->magic = PARTY_MAGIC;
	m->kind = (uint8_t)kind;
	m->player = (uint8_t)partyLocal();
	m->ready = own->ready;
	m->difficulty = (uint8_t)P.difficulty;
	m->hero = (uint8_t)own->hero;
	m->selected = own->selected >= 0 ? (uint8_t)own->selected : NO_HERO;
	m->palette = (uint8_t)own->palette;
	m->build = P.build;
	m->dataHash = P.dataHash;
	m->startGen = P.startGen;
	m->own = P.own;
	snprintf(m->name, sizeof(m->name), "%s", P.ownName);
}

static void sendMsg(const PartyMsg* m)
{
	NetLink link = netlinkLink();
	link.send(link.ctx, m, sizeof(*m));
}

static void sendKind(int kind, int times)
{
	PartyMsg m;
	fillMsg(&m, kind);
	for (int i = 0; i < times; i++)
		sendMsg(&m);
}

void partyLeave(void)
{
	if (P.state == PARTY_ONLINE && !P.busy)
		sendKind(MSG_LEAVING, 4);
	offline(PARTY_NOTE_NONE);
}

void partyKick(void)
{
	if (P.state != PARTY_ONLINE || !P.host || !P.members[1].here || P.starting || P.started)
		return;
	clearMember(1);
	P.kicking = KICK_UPDATES;
}

void partySetOwn(int hero, int selected, int palette, bool ready, const PlayerControls* controls)
{
	PartyMember* m = &P.members[partyLocal()];
	m->here = true;
	m->hero = hero;
	m->selected = selected;
	m->palette = palette;
	m->ready = ready;
	P.own = *controls;
	if (P.state == PARTY_ONLINE)
		snprintf(m->name, sizeof(m->name), "%s", P.ownName);
}

int partyTakeNote(void)
{
	int n = P.note;
	P.note = PARTY_NOTE_NONE;
	return n;
}

void partyGiveNote(int note) { P.note = note; }

// The found networks as the list shows them
static void readFound(void)
{
	P.foundCount = 0;
	for (int i = 0; i < P.rawCount && i < PARTY_MAX_FOUND; i++) {
		const NetFound* r = &P.raw[i];
		PartyFound* f = &P.found[P.foundCount++];
		memset(f, 0, sizeof(*f));
		snprintf(f->name, sizeof(f->name), "%s", r->host);
		f->members = 1;
		f->hero[0] = f->hero[1] = -1;
		f->palette[0] = f->palette[1] = 1;
		f->difficulty = 1;
		PartyBeacon b;
		if (r->appdataSize < sizeof(b)) // (another build's)
			continue;
		memcpy(&b, r->appdata, sizeof(b));
		if (b.magic != PARTY_MAGIC)
			continue;
		f->same = b.build == P.build && b.dataHash == P.dataHash;
		if (!f->same)
			continue;
		f->difficulty = b.difficulty < 3 ? b.difficulty : 1;
		f->members = b.members;
		f->playing = b.playing != 0;
		for (int k = 0; k < PARTY_MAX; k++) {
			f->hero[k] = b.hero[k] == NO_HERO ? -1 : b.hero[k];
			f->palette[k] = b.palette[k];
		}
	}
}

// The thread's last job's result
static void takeJob(void)
{
	if (!P.busy || !P.jobDone)
		return;
	__dmb();
	P.busy = P.jobDone = false;
	if (P.next != JOB_NONE) { // (given up meanwhile: what it did is undone by the next, a leave's)
		if (P.next == JOB_CREATE)
			P.beacon = beaconNow(false);
		giveJob();
		return;
	}
	switch (P.state) {
	case PARTY_CREATING:
		if (!P.jobOk) {
			offline(PARTY_NOTE_WIRELESS);
			break;
		}
		P.state = PARTY_ONLINE;
		P.heardMs = nowMs();
		P.startGen = 0;
		P.beaconIn = P.others = P.kicking = 0;
		playlogNote("party: created");
		break;
	case PARTY_JOINING:
		if (!P.jobOk) { // (gone, or another 3DS took the place meanwhile)
			offline(PARTY_NOTE_DISCONNECTED);
			break;
		}
		P.heardMs = nowMs();
		P.startGen = 0;
		break; // (in once the host's heard from)
	default:
		if (P.searching) {
			P.searching = false;
			if (P.jobOk)
				readFound();
			else
				offline(PARTY_NOTE_WIRELESS);
		}
		break;
	}
}

static void takeGame(const PartyMsg* s)
{
	PartyGame* g = &P.game;
	memset(g, 0, sizeof(*g));
	g->local = partyLocal();
	g->difficulty = s->difficulty;
	g->disableShake = s->shake != 0;
	g->seed = s->seed;
	for (int k = 0; k < PARTY_MAX; k++) {
		g->hero[k] = s->heroes[k];
		g->palette[k] = s->palettes[k];
		g->controls[k] = s->controls[k];
	}
	P.started = true;
	P.starting = false;
	playlogNote("party: the game starts (player %d, heroes %d %d, difficulty %d)", g->local + 1, g->hero[0], g->hero[1],
	            g->difficulty);
}

static void takeMsg(const PartyMsg* m)
{
	if (m->build != P.build || m->dataHash != P.dataHash) { // (the list says so first: this is for a beacon's too old)
		if (!P.host)
			offline(PARTY_NOTE_VERSION);
		return;
	}
	P.heardMs = nowMs();
	if (P.host && P.kicking) // (on its way out)
		return;
	PartyMember* o = &P.members[other()];
	switch (m->kind) {
	case MSG_KICK:
		if (!P.host)
			offline(PARTY_NOTE_KICKED);
		return;
	case MSG_LEAVING:
		if (P.host)
			clearMember(1);
		else
			offline(PARTY_NOTE_LEFT);
		return;
	case MSG_START:
		// (answered by our states from here on; a hero changed as it was on its way: not answered, the host's asked again)
		if (!P.host && !P.started && P.members[1].ready && m->startGen && m->heroes[1] == P.members[1].selected &&
		    m->palettes[1] == P.members[1].palette) {
			P.startGen = m->startGen;
			takeGame(m);
		}
		return;
	case MSG_STATE:
		if (!o->here)
			playlogNote("party: %s is in", P.host ? "a guest" : "this 3DS");
		o->here = true;
		snprintf(o->name, sizeof(o->name), "%.*s", PARTY_NAME - 1, m->name);
		o->hero = m->hero;
		o->selected = m->selected == NO_HERO ? -1 : m->selected;
		o->palette = m->palette;
		o->ready = m->ready != 0;
		P.theirs = m->own;
		if (!P.host) {
			P.difficulty = m->difficulty < 3 ? m->difficulty : 1;
			if (P.state == PARTY_JOINING)
				P.state = PARTY_ONLINE;
		} else if (P.starting && m->startGen == P.startMsg.startGen) {
			takeGame(&P.startMsg);
		}
		return;
	}
}

void partyUpdate(void)
{
	takeJob();
	giveJob();
	bool in = !P.busy && (P.state == PARTY_ONLINE || P.state == PARTY_JOINING);
	if (!in)
		return;
	// What the other 3DS said
	NetLink link = netlinkLink();
	PartyMsg m;
	size_t n;
	while (!P.busy && P.state != PARTY_OFFLINE && (n = link.recv(link.ctx, &m, sizeof(m))) > 0)
		if (n == sizeof(m) && m.magic == PARTY_MAGIC && m.player == other()) {
			m.name[PARTY_NAME - 1] = 0;
			takeMsg(&m);
		}
	if (P.busy || P.state == PARTY_OFFLINE)
		return;
	// Gone: the host's network, the other 3DS, or nothing heard
	int others = netlinkOthers();
	uint32_t silent = nowMs() - P.heardMs;
	bool here = P.members[other()].here;
	if (P.host) {
		if (others < 0) {
			offline(PARTY_NOTE_DISCONNECTED);
			return;
		}
		if (others > 0 && P.others == 0) // (one's just come in: the time it has to say who it is from here)
			P.heardMs = nowMs(), silent = 0;
		P.others = others;
		// (gone, or never said a word we know, another version's: its place freed, the party goes on for the next one)
		if ((here && others == 0) || (others > 0 && silent > (here ? SILENT_MS : FIRST_MS))) {
			if (others > 0)
				netlinkEject();
			clearMember(1);
			P.heardMs = nowMs();
			P.starting = false;
		}
	} else if (others < 0 || silent > (here ? SILENT_MS : FIRST_MS)) {
		offline(PARTY_NOTE_DISCONNECTED);
		return;
	}
	if (P.starting && nowMs() - P.startMs > START_WAIT_MS) { // (no answer: it'll be found gone, or tried again)
		P.starting = false;
		playlogNote("party: the start wasn't answered");
	}
	if (P.kicking > 0) {
		sendKind(MSG_KICK, 1);
		if (--P.kicking == 0 || others == 0) {
			netlinkEject();
			P.kicking = 0;
			P.heardMs = nowMs();
		}
	}
	// Ours
	sendKind(MSG_STATE, 1);
	if (P.starting)
		sendMsg(&P.startMsg);
	if (P.host && --P.beaconIn <= 0) {
		PartyBeacon b = beaconNow(P.started);
		if (memcmp(&b, &P.beacon, sizeof(b)) != 0 && netlinkSetAppdata(&b, sizeof(b)))
			P.beacon = b;
		P.beaconIn = BEACON_EVERY;
	}
}

void partyStart(bool disableShake)
{
	if (P.state != PARTY_ONLINE || !P.host || P.starting || P.started || P.kicking || !P.members[1].here)
		return;
	fillMsg(&P.startMsg, MSG_START);
	PartyMsg* s = &P.startMsg;
	s->shake = disableShake; // (the host's option: the camera's shake is the game's)
	s->seed = (uint32_t)svcGetSystemTick() ^ nowMs();
	s->startGen = s->seed | 1; // (this start's own number: a party left and made again can't repeat one)
	for (int k = 0; k < PARTY_MAX; k++) {
		s->heroes[k] = (uint8_t)P.members[k].selected;
		s->palettes[k] = (uint8_t)P.members[k].palette;
	}
	s->controls[0] = P.own;
	s->controls[1] = P.theirs;
	P.starting = true;
	P.startMs = nowMs();
}

bool partyStarting(void) { return P.starting; }
bool partyStarted(void) { return P.started; }
const PartyGame* partyGame(void) { return &P.game; }

void partyExit(void)
{
	if (P.thread) {
		if (P.state == PARTY_ONLINE && !P.busy)
			sendKind(MSG_LEAVING, 4);
		P.quit = true;
		LightEvent_Signal(&P.wake);
		threadJoin(P.thread, U64_MAX);
		threadFree(P.thread);
		P.thread = NULL;
		P.busy = P.jobDone = false;
	}
	P.next = JOB_NONE;
	P.state = PARTY_OFFLINE;
	P.starting = P.started = P.searching = P.wirelessOn = false;
	netlinkExit();
	aptSetSleepAllowed(true);
}
