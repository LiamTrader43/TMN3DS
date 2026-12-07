#include "lobby.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "data.h"
#include "frontend.h"
#include "netlink.h"
#include "netplay.h"
#include "playlog.h"
#include "viewers.h"

#define LOBBY_MAGIC     0x4C4E4D54u // "TMNL"
#define COOP_BUILD      TMN_VERSION " c2" // (raised when what the 3DSes send each other changes: both need the same)
#define LOBBY_STATE     1           // a 3DS's choices, sent every frame
#define LOBBY_START     2           // the host's game: every 3DS starts it
#define MAX_LOBBY_CHARS 16
#define STAGE_COUNT     16
#define SILENT_MS       5000        // (the other 3DS gone, nothing heard for this long)
#define START_WAIT_MS   3000        // (the host waits this long for the other to say it's starting)

typedef struct {
	uint32_t magic;
	uint8_t  kind, player, ready, palette;
	uint32_t dataHash;              // (the game's data and version: both 3DSes' must be the same)
	char     version[12];
	char     name[24];
	char     animProject[24];
	uint8_t  stage, difficulty, shake, pad; // (the host's game)
	uint32_t seed, startGen;        // (a start's; a state's: the start it's starting)
	char     projects[NET_MAX_PLAYERS][24]; // (a start: every player's character and palette, as the host has them)
	uint8_t  palettes[NET_MAX_PLAYERS];
	PlayerControls own;             // (this 3DS's control options)
	PlayerControls controls[NET_MAX_PLAYERS]; // (a start: every player's)
} LobbyMsg;

typedef struct {
	char project[24], name[32];
} LobbyChar;

static LobbyChar gLChars[MAX_LOBBY_CHARS];
static int       gLCharCount;
static uint32_t  gDataHash;
static C2D_TextBuf gLobbyText;

static uint32_t fnv(uint32_t h, const void* data, size_t n)
{
	const uint8_t* p = data;
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static uint32_t nowMs(void) { return (uint32_t)osGetTime(); }

// The characters the character select has (menu/Frontend.txt's whose animations the data has), and the data's hash
static void loadLobbyData(void)
{
	gLCharCount = 0;
	gDataHash = fnv(2166136261u, COOP_BUILD, strlen(COOP_BUILD));
	size_t size;
	char* raw = dataReadFile("menu/Frontend.txt", &size);
	if (raw) {
		gDataHash = fnv(gDataHash, raw, size);
		char* t = realloc(raw, size + 1);
		if (!t) {
			free(raw);
		} else {
			t[size] = 0;
			for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
				if (strncmp(line, "character\t", 10) || gLCharCount >= MAX_LOBBY_CHARS)
					continue;
				char* f[4] = { line };
				int n = 1;
				for (char* p = line; *p && n < 4; p++)
					if (*p == '\t') {
						*p = 0;
						f[n++] = p + 1;
					}
				if (n < 4)
					continue;
				char* tab = strchr(f[3], '\t');
				if (tab)
					*tab = 0;
				char rel[96], path[256];
				struct stat st;
				snprintf(rel, sizeof(rel), "anim/Players/%s/%s.anm", f[2], f[2]);
				dataPath(rel, path, sizeof(path));
				if (stat(path, &st) != 0)
					continue;
				LobbyChar* c = &gLChars[gLCharCount++];
				snprintf(c->project, sizeof(c->project), "%s", f[2]);
				snprintf(c->name, sizeof(c->name), "%s", f[3]);
			}
			free(t);
		}
	}
	static const char* const kFiles[] = { "characters.bin", "attacks.bin" };
	for (int i = 0; i < 2; i++) {
		raw = dataReadFile(kFiles[i], &size);
		if (raw) {
			gDataHash = fnv(gDataHash, raw, size);
			free(raw);
		}
	}
}

// This 3DS's control options (the options menu's)
static PlayerControls ownControls(void)
{
	return (PlayerControls){ gGrabEscapeMash, gAutoBackAttack, gSprintOnAnalogFlickOverride > 0 };
}

static const char* charName(const char* project)
{
	for (int i = 0; i < gLCharCount; i++)
		if (!strcmp(gLChars[i].project, project))
			return gLChars[i].name;
	return project[0] ? project : "?";
}

// The top screen: black, the screen's name
static void drawTop(C3D_RenderTarget* top, const char* line)
{
	if (!gLobbyText)
		gLobbyText = C2D_TextBufNew(256);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	C2D_TextBufClear(gLobbyText);
	C2D_Text t;
	C2D_TextParse(&t, gLobbyText, "Local wireless co-op");
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_AlignCenter | C2D_WithColor, 200, 90, 0.5f, 0.9f, 0.9f, C2D_Color32(255, 255, 255, 255));
	if (line && line[0]) {
		C2D_TextParse(&t, gLobbyText, line);
		C2D_TextOptimize(&t);
		C2D_DrawText(&t, C2D_AlignCenter | C2D_WithColor, 200, 130, 0.5f, 0.6f, 0.6f, C2D_Color32(200, 200, 200, 255));
	}
	C3D_FrameEnd(0);
}

static void sendMsg(const LobbyMsg* m)
{
	NetLink link = netlinkLink();
	link.send(link.ctx, m, sizeof(*m));
}

static const char* const kDifficulty[3] = { "Easy", "Normal", "Hard" };

static const char* endNote(const GameCoop* c, char* buf, size_t size)
{
	switch (c->ended) {
	case COOP_END_TITLE: return "The game's over.";
	case COOP_END_MENU: return "Back from the pause menu.";
	case COOP_END_LEFT: return "The other player left the game.";
	case COOP_END_LOST: return "The other 3DS stopped answering.";
	case COOP_END_DESYNC:
		snprintf(buf, size, "The games went out of step (frame %lld).", (long long)c->desyncFrame);
		return buf;
	}
	return "";
}

// ---- The loopback: an in-memory 3DS in the game (the solo test; the self-test build's) ----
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
#ifdef COOP_SELFTEST
		if (p->local == 0)
			in = coopSelftestInput(f);
		else
#endif
		if (f >= LOOP_LAG + NET_INPUT_DELAY && f - LOOP_LAG < p->have[0])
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
	coop.controls[0] = coop.controls[1] = ownControls();
	coop.disableShake = !frontendShakingEnabled();
	coop.link = (NetLink){ NULL, loopSend, loopRecv };
	gameRun(top, NULL, 0, 0, NULL, &coop);
	return coop;
}

void lobbySelfTest(C3D_RenderTarget* top)
{
	loadLobbyData();
	int stage = 1, difficulty = 1, guest = 0;
	char p1[24] = "Leo", p2[24] = "Raphael";
	FILE* f = fopen(TMN_DATA_ROOT "demo/coop_selftest.cfg", "r");
	if (f) {
		if (fscanf(f, "%d %23s %23s %d %d", &stage, p1, p2, &difficulty, &guest) < 1)
			stage = 1;
		fclose(f);
	}
	GameCoop c = runSolo(top, stage, p1, p2, difficulty, 1234, guest ? 1 : 0);
	char buf[64];
	playlogNote("coop selftest: over: %s", endNote(&c, buf, sizeof(buf)));
	playlogFlush();
}

enum { L_MENU, L_HOSTING, L_SEARCHING, L_ROOM };

bool lobbyRun(C3D_RenderTarget* top)
{
	consoleClear();
	loadLobbyData();
	if (!gLCharCount || !netlinkInit()) {
		printf(!gLCharCount ? "No characters found in the game's data.\n"
		                    : "The local wireless can't start.\nIs the 3DS's wireless switched on?\n");
		printf("\nB: back\n");
		while (aptMainLoop()) {
			hidScanInput();
			if (hidKeysDown() & (KEY_B | KEY_START))
				return true;
			drawTop(top, "");
		}
		return false;
	}
	aptSetSleepAllowed(false); // (a closed lid would leave the other 3DS waiting)
	char own[32], note[96] = "", buf[64];
	netlinkOwnName(own, sizeof(own));
	int state = L_MENU, sel = 0, foundCount = 0, scanIn = 0;
	NetFound found[NETLINK_MAX_FOUND];
	int myChar = 0, stage = 1, difficulty = 1;
	bool ready = false, closing = false, done = false, redraw = true;
	LobbyMsg other = { 0 };
	bool otherHeard = false;
	uint32_t otherHeardMs = 0, startedGen = 0;
	while (!done) {
		if (!aptMainLoop()) {
			closing = true;
			break;
		}
		hidScanInput();
		u32 down = hidKeysDown();
		bool host = netlinkIsHost();
		int me = host ? 0 : 1;
		const char* topLine = "";

		// What the other 3DS said
		LobbyMsg in;
		NetLink link = netlinkLink();
		size_t n;
		LobbyMsg start = { 0 };
		bool startHeard = false;
		while (state == L_ROOM && (n = link.recv(link.ctx, &in, sizeof(in))) > 0) {
			if (n >= 4 && n != sizeof(in) && in.magic == LOBBY_MAGIC && !note[0]) { // (another build's lobby)
				snprintf(note, sizeof(note), "The other 3DS has another co-op build.");
				redraw = true;
			}
			if (n != sizeof(in) || in.magic != LOBBY_MAGIC || in.player == me)
				continue; // (another kind of packet: an earlier game's inputs)
			if (in.kind == LOBBY_START && !host) {
				start = in;
				startHeard = true;
				continue;
			}
			if (memcmp(&in, &other, sizeof(in)))
				redraw = true;
			other = in;
			if (!otherHeard)
				redraw = true;
			otherHeard = true;
			otherHeardMs = nowMs();
		}

		switch (state) {
		case L_MENU:
			topLine = "Y: host a game   X: join a game   B: back";
			if (down & KEY_Y) {
				uint8_t appdata[16] = { 'T', 'M', 'N', 'L' };
				memcpy(appdata + 4, COOP_BUILD, strlen(COOP_BUILD) < 12 ? strlen(COOP_BUILD) : 12);
				if (netlinkHost(appdata, sizeof(appdata))) {
					state = L_HOSTING;
					note[0] = 0;
				} else {
					snprintf(note, sizeof(note), "Couldn't host (is the wireless on?)");
				}
				redraw = true;
			} else if (down & KEY_X) {
				state = L_SEARCHING;
				foundCount = 0;
				sel = 0;
				scanIn = 0;
				note[0] = 0;
				redraw = true;
			} else if (down & KEY_SELECT) { // (the solo test: P2 copies P1, no other 3DS)
				GameCoop c = runSolo(top, 1, gLChars[0].project, gLChars[gLCharCount > 2 ? 2 : 0].project, 1,
				                     (uint32_t)svcGetSystemTick(), 0);
				if (c.ended == COOP_END_QUIT) {
					closing = done = true;
					break;
				}
				snprintf(note, sizeof(note), "Solo test: %s", endNote(&c, buf, sizeof(buf)));
				consoleClear();
				redraw = true;
			} else if (down & KEY_B) {
				done = true;
			}
			break;
		case L_HOSTING:
			topLine = "Waiting for another 3DS to join";
			if (netlinkOthers() > 0) {
				state = L_ROOM;
				otherHeard = false;
				otherHeardMs = nowMs();
				ready = false;
				redraw = true;
			} else if (down & KEY_B) {
				netlinkLeave();
				state = L_MENU;
				redraw = true;
			}
			break;
		case L_SEARCHING:
			topLine = "Looking for games nearby";
			if (--scanIn <= 0) { // (a scan blocks a moment: one a second)
				int before = foundCount;
				foundCount = netlinkScan(found, NETLINK_MAX_FOUND);
				if (sel >= foundCount)
					sel = foundCount ? foundCount - 1 : 0;
				scanIn = 60;
				redraw |= foundCount != before || foundCount;
			}
			if ((down & KEY_DUP) && sel > 0) {
				sel--;
				redraw = true;
			} else if ((down & KEY_DDOWN) && sel + 1 < foundCount) {
				sel++;
				redraw = true;
			} else if ((down & KEY_A) && foundCount) {
				if (netlinkJoin(sel)) {
					state = L_ROOM;
					otherHeard = false;
					otherHeardMs = nowMs();
					ready = false;
				} else {
					snprintf(note, sizeof(note), "Couldn't join that game.");
				}
				redraw = true;
			} else if (down & KEY_B) {
				state = L_MENU;
				redraw = true;
			}
			break;
		case L_ROOM: {
			topLine = host ? "START: play   B: leave" : "A: ready   B: leave";
			// (gone: the host's network, or the other 3DS)
			int others = netlinkOthers();
			if (others < 0 || (host && others == 0) || (otherHeard && nowMs() - otherHeardMs > SILENT_MS) ||
			    (!otherHeard && nowMs() - otherHeardMs > 4 * SILENT_MS)) {
				snprintf(note, sizeof(note), "The other 3DS left.");
				if (host && others == 0) { // (the network's still up: the next one can join)
					state = L_HOSTING;
				} else {
					netlinkLeave();
					state = L_MENU;
				}
				otherHeard = false;
				redraw = true;
				break;
			}
			if (down & KEY_B) {
				netlinkLeave();
				state = L_MENU;
				note[0] = 0;
				redraw = true;
				break;
			}
			if (down & (KEY_DLEFT | KEY_DRIGHT)) {
				myChar = (myChar + ((down & KEY_DRIGHT) ? 1 : gLCharCount - 1)) % gLCharCount;
				ready = false;
				redraw = true;
			}
			bool sameData = otherHeard && other.dataHash == gDataHash;
			bool sameChar = otherHeard && !strcmp(other.animProject, gLChars[myChar].project);
			if (!host && (down & KEY_A) && sameData && !sameChar) {
				ready = !ready;
				redraw = true;
			}
			if (host && (down & (KEY_L | KEY_R))) {
				stage = (stage - 1 + ((down & KEY_R) ? 1 : STAGE_COUNT - 1)) % STAGE_COUNT + 1;
				redraw = true;
			}
			if (host && (down & KEY_X)) {
				difficulty = (difficulty + 1) % 3;
				redraw = true;
			}
			// This 3DS's choices
			LobbyMsg m = { LOBBY_MAGIC, LOBBY_STATE, (uint8_t)me, ready, 1, gDataHash };
			snprintf(m.version, sizeof(m.version), "%s", TMN_VERSION);
			snprintf(m.name, sizeof(m.name), "%.23s", own);
			snprintf(m.animProject, sizeof(m.animProject), "%s", gLChars[myChar].project);
			m.stage = (uint8_t)stage;
			m.difficulty = (uint8_t)difficulty;
			m.startGen = startedGen;
			m.own = ownControls();
			sendMsg(&m);
			// The game: the host's START once the other's ready (with a character of its own)
			GameCoop coop = { .players = 2, .link = netlinkLink() };
			bool go = false;
			if (host && (down & KEY_START) && sameData && !sameChar && other.ready) {
				LobbyMsg s = m;
				s.kind = LOBBY_START;
				s.shake = !frontendShakingEnabled(); // (the host's option: the camera's shake is the game's)
				s.seed = (uint32_t)svcGetSystemTick() ^ nowMs();
				s.startGen = s.seed | 1; // (this start's own number: a lobby left and entered again can't repeat one)
				s.controls[0] = m.own;
				s.controls[1] = other.own;
				snprintf(s.projects[0], sizeof(s.projects[0]), "%s", gLChars[myChar].project);
				snprintf(s.projects[1], sizeof(s.projects[1]), "%s", other.animProject);
				s.palettes[0] = s.palettes[1] = 1;
				// (sent until the other says it's starting it, a few seconds at most)
				uint32_t t0 = nowMs();
				bool answered = false;
				while (!answered && nowMs() - t0 < START_WAIT_MS && aptMainLoop()) {
					sendMsg(&s);
					gspWaitForVBlank();
					while ((n = link.recv(link.ctx, &in, sizeof(in))) > 0)
						if (n == sizeof(in) && in.magic == LOBBY_MAGIC && in.player != me && in.startGen == s.startGen)
							answered = true;
				}
				if (answered) {
					start = s;
					go = true;
				} else {
					snprintf(note, sizeof(note), "The other 3DS didn't answer.");
					redraw = true;
				}
			} else if (startHeard && start.startGen != startedGen) { // (the other 3DS's told: starting it)
				startedGen = start.startGen;
				m.startGen = startedGen;
				for (int i = 0; i < 8; i++)
					sendMsg(&m);
				go = true;
			}
			if (go) {
				coop.local = me;
				for (int k = 0; k < NET_MAX_PLAYERS; k++) {
					snprintf(coop.animProject[k], sizeof(coop.animProject[k]), "%s", start.projects[k]);
					coop.palette[k] = start.palettes[k];
					coop.controls[k] = start.controls[k];
				}
				coop.stage = start.stage;
				coop.difficulty = start.difficulty;
				coop.disableShake = start.shake;
				coop.seed = start.seed;
				gameRun(top, NULL, 0, 0, NULL, &coop);
				if (coop.ended == COOP_END_QUIT) {
					closing = true;
					done = true;
					break;
				}
				snprintf(note, sizeof(note), "%s", endNote(&coop, buf, sizeof(buf)));
				ready = false;
				otherHeardMs = nowMs();
				consoleClear();
				redraw = true;
			}
			break;
		}
		}
		if (done)
			break;

		drawTop(top, topLine);
		if (redraw) {
			redraw = false;
			consoleClear();
			printf("\x1b[1;1HLocal wireless co-op (test)\n\n");
			if (state == L_MENU) {
				printf("  Y  Host a game\n  X  Join a game\n  SELECT  Solo test (P2 copies you)\n  B  Back\n\n");
				printf("Both 3DSes need this version (%s)\nand data built from the same game.\n", COOP_BUILD);
			} else if (state == L_HOSTING) {
				printf("Hosting as %s.\nWaiting for another 3DS to join...\n\n  B  Stop\n", own);
			} else if (state == L_SEARCHING) {
				printf("Games nearby:\n\n");
				if (!foundCount)
					printf("  (none yet)\n");
				for (int i = 0; i < foundCount; i++) {
					char ver[13] = "";
					if (found[i].appdataSize >= 16 && !memcmp(found[i].appdata, "TMNL", 4))
						memcpy(ver, found[i].appdata + 4, 12);
					printf("%s %-20s %s%s\n", i == sel ? ">" : " ", found[i].host, ver,
					       strcmp(ver, COOP_BUILD) ? " (other version)" : "");
				}
				printf("\n  A  Join   B  Back\n");
			} else {
				printf("You:   %s%s\n", own, host ? " (host)" : "");
				printf("Other: %s%s\n\n", otherHeard ? other.name : "...", otherHeard && other.ready ? "  READY" : "");
				printf("Your character:  < %s >\n", gLChars[myChar].name);
				printf("Theirs:          %s\n\n", otherHeard ? charName(other.animProject) : "...");
				int st = host ? stage : otherHeard ? other.stage : 1, df = host ? difficulty : otherHeard ? other.difficulty : 1;
				printf("Stage:      %d%s\n", st, host ? "  (L/R)" : "");
				printf("Difficulty: %s%s\n\n", kDifficulty[df % 3], host ? "  (X)" : "");
				if (otherHeard && other.dataHash != gDataHash)
					printf("The other 3DS's game or data differs:\nboth need the same version and data.\n\n");
				else if (otherHeard && !strcmp(other.animProject, gLChars[myChar].project))
					printf("You both picked the same character.\n\n");
				printf(host ? "  START  Play (once they're ready)\n" : "  A  Ready\n");
				printf("  Left/Right  Character\n  B  Leave\n");
			}
			if (note[0])
				printf("\n%s\n", note);
		}
	}
	netlinkExit();
	aptSetSleepAllowed(true);
	consoleClear();
	return !closing;
}
