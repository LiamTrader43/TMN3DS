// Local wireless speed test: how fast one 3DS can send another a block of data over UDS, the way joining a co-op game
// in progress would send the game's state. Two 3DSes run it: one hosts (A), the other joins (B). The host then runs:
//   1. burst, to the other 3DS (unicast): 3 seconds of packets as fast as it can, counting what arrives
//   2. burst, broadcast (as the game's lockstep sends its inputs)
//   3. a 2 MB transfer, unicast: rounds of the chunks not acknowledged yet until all have arrived, each checked
//   4. the same 2 MB transfer, broadcast
// and shows the results on both 3DSes. Build: tools/uds_speedtest/build.sh.
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define WLANCOMM_ID   0x544D4E53u // ("TMNS": its own networks, apart from the game's)
#define DATA_CHANNEL  1
#define BIG_RECVBUF   0x20000      // (the receive buffer asked for first; the game's default if that fails)
#define SHAREDMEM     0x24000
static const char kPassphrase[] = "TMN3DS speed test 1";

enum { T_HELLO = 1, T_BEGIN, T_BURST, T_BURST_END, T_REPORT, T_CHUNK, T_POLL, T_ACKMAP, T_RESULTS, T_QUIT };

#define BURST_MS      3000
#define BURST_MAX     65536
#define XFER_BYTES    (2 * 1024 * 1024)
#define CHUNK_DATA    1400
#define XFER_CHUNKS   ((XFER_BYTES + CHUNK_DATA - 1) / CHUNK_DATA)
#define XFER_TIMEOUT  60000

typedef struct {
	u8  type, test;
	u16 round;
	u32 index;
} Hdr;

static udsBindContext gBind;
static u32            gRecvBuf;
static bool           gIsNew;
static u8             gPacket[UDS_DATAFRAME_MAXSIZE];
static u8             gSeen[BURST_MAX / 8];
static u8             gAcked[(XFER_CHUNKS + 7) / 8];
static char           gResults[1200];

static u64 nowMs(void) { return osGetTime(); }

// The results, added to sdmc:/3ds/TMN3DS/speedtest.txt (each run after the last; both 3DSes write theirs)
static void saveResults(const char* text, const char* role)
{
	mkdir("sdmc:/3ds", 0777);
	mkdir("sdmc:/3ds/TMN3DS", 0777);
	FILE* f = fopen("sdmc:/3ds/TMN3DS/speedtest.txt", "a");
	if (!f)
		return;
	time_t t = time(NULL);
	struct tm* tm = gmtime(&t);
	char when[32] = "?";
	if (tm)
		strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", tm);
	fprintf(f, "=== %s, this 3DS: %s (%s)\n%s\n", when, role, gIsNew ? "New 3DS" : "Old 3DS", text);
	fclose(f);
	printf("(saved to /3ds/TMN3DS/speedtest.txt)\n");
}

static bool bitGet(const u8* b, u32 i) { return b[i >> 3] & (1u << (i & 7)); }
static void bitSet(u8* b, u32 i) { b[i >> 3] |= (u8)(1u << (i & 7)); }

// A chunk's bytes: a fixed pseudo-random pattern of its index (the receiver checks them)
static void chunkFill(u32 index, u8* out, size_t n)
{
	u32 x = index * 2654435761u ^ 0x9E3779B9u;
	if (!x)
		x = 1;
	for (size_t i = 0; i < n; i++) {
		x ^= x << 13;
		x ^= x >> 17;
		x ^= x << 5;
		out[i] = (u8)x;
	}
}

static size_t chunkSize(u32 index)
{
	u32 left = XFER_BYTES - index * CHUNK_DATA;
	return left < CHUNK_DATA ? left : CHUNK_DATA;
}

// Sends, retrying while the system's send queue is full; counts those retries
static bool sendPacket(u16 to, const void* buf, size_t size, u32* busy)
{
	u8 flags = UDS_SENDFLAG_Default | (to == UDS_BROADCAST_NETWORKNODEID ? UDS_SENDFLAG_Broadcast : 0);
	for (int tries = 0; tries < 20000; tries++) {
		Result r = udsSendTo(to, DATA_CHANNEL, flags, buf, size);
		if (R_SUCCEEDED(r))
			return true;
		if (UDS_CHECK_SENDTO_FATALERROR(r)) {
			printf("send failed: %08lX\n", r);
			return false;
		}
		if (busy)
			(*busy)++;
		svcSleepThread(50000);
	}
	return false;
}

static size_t pull(u16* from)
{
	size_t got = 0;
	if (R_FAILED(udsPullPacket(&gBind, gPacket, sizeof(gPacket), &got, from)))
		return 0;
	return got;
}

static bool connected(void)
{
	udsConnectionStatus st;
	return R_SUCCEEDED(udsGetConnectionStatus(&st)) && st.total_nodes >= 2;
}

static bool startPressed(void)
{
	hidScanInput();
	return hidKeysDown() & KEY_START;
}

// ---- Host ----

static void sendBegin(u16 to, u8 test)
{
	Hdr h = { T_BEGIN, test, 0, 0 };
	for (int i = 0; i < 5; i++) {
		sendPacket(to, &h, sizeof(h), NULL);
		svcSleepThread(20000000);
	}
}

// A burst: packets as fast as they go for BURST_MS; the other 3DS's count of the ones that arrived
static void runBurst(u16 client, u16 to, u8 test, const char* name)
{
	printf("\n%s: sending for %d s...\n", name, BURST_MS / 1000);
	sendBegin(client, test);
	u32 busy = 0, sent = 0;
	u8 buf[UDS_DATAFRAME_MAXSIZE];
	memset(buf, 0xA5, sizeof(buf));
	u64 t0 = nowMs();
	while (nowMs() - t0 < BURST_MS && sent < BURST_MAX) {
		Hdr h = { T_BURST, test, 0, sent };
		memcpy(buf, &h, sizeof(h));
		if (!sendPacket(to, buf, sizeof(buf), &busy))
			break;
		sent++;
	}
	u64 sendMs = nowMs() - t0;
	// (the end, until the report comes back)
	u32 got = 0, recvMs = 0;
	bool reported = false;
	u64 t1 = nowMs(), lastEnd = 0;
	while (!reported && nowMs() - t1 < 4000) {
		if (nowMs() - lastEnd > 50) {
			Hdr h = { T_BURST_END, test, 0, sent };
			sendPacket(client, &h, sizeof(h), NULL);
			lastEnd = nowMs();
		}
		u16 from;
		size_t n;
		while ((n = pull(&from)) >= sizeof(Hdr) + 8) {
			Hdr h;
			memcpy(&h, gPacket, sizeof(h));
			if (h.type == T_REPORT && h.test == test) {
				memcpy(&got, gPacket + sizeof(Hdr), 4);
				memcpy(&recvMs, gPacket + sizeof(Hdr) + 4, 4);
				reported = true;
			}
		}
		svcSleepThread(1000000);
	}
	char line[200];
	if (!reported)
		snprintf(line, sizeof(line), "%s: no report back (sent %lu)\n", name, sent);
	else {
		float kbs = recvMs ? (float)got * sizeof(buf) / 1024.0f / (recvMs / 1000.0f) : 0;
		float lost = sent ? 100.0f * (sent - got) / sent : 0;
		snprintf(line, sizeof(line), "%s: %.0f KB/s arrived, %.1f%% lost\n  (sent %lu in %llu ms, busy %lu)\n", name,
		         kbs, lost, sent, sendMs, busy);
	}
	printf("%s", line);
	strncat(gResults, line, sizeof(gResults) - strlen(gResults) - 1);
}

// A 2 MB transfer: rounds of every chunk not acknowledged yet, then a poll for the other 3DS's map of what arrived
static void runTransfer(u16 client, u16 to, u8 test, const char* name)
{
	printf("\n%s: 2 MB...\n", name);
	sendBegin(client, test);
	memset(gAcked, 0, sizeof(gAcked));
	u32 acked = 0, busy = 0, chunksSent = 0, bad = 0;
	u16 round = 0;
	u8 buf[sizeof(Hdr) + CHUNK_DATA];
	u64 t0 = nowMs();
	bool failed = false;
	while (acked < XFER_CHUNKS && !failed) {
		round++;
		for (u32 i = 0; i < XFER_CHUNKS; i++) {
			if (bitGet(gAcked, i))
				continue;
			Hdr h = { T_CHUNK, test, round, i };
			memcpy(buf, &h, sizeof(h));
			size_t n = chunkSize(i);
			chunkFill(i, buf + sizeof(h), n);
			if (!sendPacket(to, buf, sizeof(h) + n, &busy)) {
				failed = true;
				break;
			}
			chunksSent++;
		}
		// (the poll, again every 20 ms, until this round's map comes back)
		bool answered = false;
		u64 tp = nowMs(), lastPoll = 0;
		while (!answered && !failed) {
			if (nowMs() - lastPoll > 20) {
				Hdr h = { T_POLL, test, round, 0 };
				sendPacket(client, &h, sizeof(h), NULL);
				lastPoll = nowMs();
			}
			u16 from;
			size_t n;
			while ((n = pull(&from)) >= sizeof(Hdr)) {
				Hdr h;
				memcpy(&h, gPacket, sizeof(h));
				if (h.type == T_ACKMAP && h.test == test && h.round == round && n >= sizeof(Hdr) + 4 + sizeof(gAcked)) {
					memcpy(&bad, gPacket + sizeof(Hdr), 4);
					memcpy(gAcked, gPacket + sizeof(Hdr) + 4, sizeof(gAcked));
					answered = true;
				}
			}
			if (nowMs() - tp > 3000 || nowMs() - t0 > XFER_TIMEOUT || startPressed())
				failed = true;
			svcSleepThread(500000);
		}
		acked = 0;
		for (u32 i = 0; i < XFER_CHUNKS; i++)
			acked += bitGet(gAcked, i);
		printf("  round %u: %lu/%u chunks there\n", round, acked, XFER_CHUNKS);
	}
	u64 ms = nowMs() - t0;
	char line[200];
	if (failed)
		snprintf(line, sizeof(line), "%s: FAILED after %llu ms (%lu/%u)\n", name, ms, acked, XFER_CHUNKS);
	else
		snprintf(line, sizeof(line), "%s: %.0f KB/s, %.2f s\n  (%u rounds, %lu resent, %lu bad, busy %lu)\n", name,
		         XFER_BYTES / 1024.0f / (ms / 1000.0f), ms / 1000.0f, round, chunksSent - XFER_CHUNKS, bad, busy);
	printf("%s", line);
	strncat(gResults, line, sizeof(gResults) - strlen(gResults) - 1);
}

static void host(void)
{
	udsNetworkStruct network;
	udsGenerateDefaultNetworkStruct(&network, WLANCOMM_ID, 0, 2);
	gRecvBuf = BIG_RECVBUF;
	if (R_FAILED(udsCreateNetwork(&network, kPassphrase, sizeof(kPassphrase), &gBind, DATA_CHANNEL, gRecvBuf))) {
		gRecvBuf = UDS_DEFAULT_RECVBUFSIZE;
		if (R_FAILED(udsCreateNetwork(&network, kPassphrase, sizeof(kPassphrase), &gBind, DATA_CHANNEL, gRecvBuf))) {
			printf("Couldn't start the network.\n");
			return;
		}
	}
	printf("Hosting (receive buffer %lu KB).\nWaiting for the other 3DS (START: quit)...\n", gRecvBuf / 1024);
	u16 client = 0;
	char otherModel[16] = "?";
	while (aptMainLoop() && !client) {
		if (startPressed())
			goto done;
		u16 from;
		size_t n;
		while ((n = pull(&from)) >= sizeof(Hdr) + 1) {
			if (gPacket[0] == T_HELLO) {
				client = from;
				snprintf(otherModel, sizeof(otherModel), "%s", gPacket[sizeof(Hdr)] ? "New 3DS" : "Old 3DS");
			}
		}
		gspWaitForVBlank();
	}
	if (!client)
		goto done;
	{
		Hdr h = { T_HELLO, 0, 0, 0 };
		u8 b[sizeof(Hdr) + 1];
		memcpy(b, &h, sizeof(h));
		b[sizeof(h)] = gIsNew;
		for (int i = 0; i < 5; i++)
			sendPacket(client, b, sizeof(b), NULL);
	}
	snprintf(gResults, sizeof(gResults), "Sender: %s, receiver: %s\nReceive buffer %lu KB\n", gIsNew ? "New 3DS" : "Old 3DS",
	         otherModel, gRecvBuf / 1024);
	printf("Joined by node %u (%s).\n", client, otherModel);
	svcSleepThread(500000000);
	runBurst(client, client, 1, "1 burst, unicast");
	runBurst(client, UDS_BROADCAST_NETWORKNODEID, 2, "2 burst, broadcast");
	runTransfer(client, client, 3, "3 transfer, unicast");
	runTransfer(client, UDS_BROADCAST_NETWORKNODEID, 4, "4 transfer, broadcast");
	{
		u8 b[sizeof(Hdr) + sizeof(gResults)];
		Hdr h = { T_RESULTS, 0, 0, 0 };
		memcpy(b, &h, sizeof(h));
		size_t len = strlen(gResults) + 1;
		memcpy(b + sizeof(h), gResults, len);
		for (int i = 0; i < 5; i++) {
			sendPacket(client, b, sizeof(h) + len, NULL);
			svcSleepThread(30000000);
		}
	}
	consoleClear();
	printf("Results:\n\n%s\nSTART: quit\n", gResults);
	saveResults(gResults, "host");
	while (aptMainLoop() && !startPressed())
		gspWaitForVBlank();
done:
	udsDestroyNetwork();
	udsUnbind(&gBind);
}

// ---- Client ----

static void client(void)
{
	printf("Looking for the host (START: quit)...\n");
	static u8 scanBuf[0x4000];
	udsNetworkScanInfo* networks = NULL;
	size_t total = 0;
	while (aptMainLoop()) {
		if (startPressed())
			return;
		free(networks);
		networks = NULL;
		total = 0;
		if (R_SUCCEEDED(udsScanBeacons(scanBuf, sizeof(scanBuf), &networks, &total, WLANCOMM_ID, 0, NULL, false)) &&
		    total > 0)
			break;
	}
	if (!total)
		return;
	bool joined = false;
	for (int tries = 0; tries < 5 && !joined; tries++) {
		gRecvBuf = BIG_RECVBUF;
		joined = R_SUCCEEDED(udsConnectNetwork(&networks[0].network, kPassphrase, sizeof(kPassphrase), &gBind,
		                                       UDS_BROADCAST_NETWORKNODEID, UDSCONTYPE_Client, DATA_CHANNEL, gRecvBuf));
		if (!joined) {
			gRecvBuf = UDS_DEFAULT_RECVBUFSIZE;
			joined = R_SUCCEEDED(udsConnectNetwork(&networks[0].network, kPassphrase, sizeof(kPassphrase), &gBind,
			                                       UDS_BROADCAST_NETWORKNODEID, UDSCONTYPE_Client, DATA_CHANNEL, gRecvBuf));
		}
	}
	free(networks);
	if (!joined) {
		printf("Couldn't join.\n");
		return;
	}
	printf("Joined (receive buffer %lu KB). Running the tests...\n", gRecvBuf / 1024);
	u8 test = 0;
	u32 got = 0, bad = 0;
	u64 first = 0, last = 0;
	bool helloAnswered = false, done = false;
	u64 lastHello = 0;
	while (aptMainLoop() && !done) {
		if (startPressed())
			break;
		if (!connected() && helloAnswered) {
			printf("The host left.\n");
			break;
		}
		if (!helloAnswered && nowMs() - lastHello > 100) {
			Hdr h = { T_HELLO, 0, 0, 0 };
			u8 b[sizeof(Hdr) + 1];
			memcpy(b, &h, sizeof(h));
			b[sizeof(h)] = gIsNew;
			sendPacket(UDS_HOST_NETWORKNODEID, b, sizeof(b), NULL);
			lastHello = nowMs();
		}
		u16 from;
		size_t n;
		while ((n = pull(&from)) >= sizeof(Hdr)) {
			Hdr h;
			memcpy(&h, gPacket, sizeof(h));
			switch (h.type) {
			case T_HELLO:
				helloAnswered = true;
				break;
			case T_BEGIN:
				if (h.test != test) {
					test = h.test;
					got = bad = 0;
					first = last = 0;
					memset(gSeen, 0, sizeof(gSeen));
					memset(gAcked, 0, sizeof(gAcked));
					printf("test %u...\n", test);
				}
				break;
			case T_BURST:
				if (h.test == test && h.index < BURST_MAX && !bitGet(gSeen, h.index)) {
					bitSet(gSeen, h.index);
					got++;
					last = nowMs();
					if (!first)
						first = last;
				}
				break;
			case T_BURST_END:
				if (h.test == test) {
					u8 b[sizeof(Hdr) + 8];
					Hdr r = { T_REPORT, test, 0, 0 };
					u32 ms = (u32)(last - first);
					memcpy(b, &r, sizeof(r));
					memcpy(b + sizeof(r), &got, 4);
					memcpy(b + sizeof(r) + 4, &ms, 4);
					sendPacket(UDS_HOST_NETWORKNODEID, b, sizeof(b), NULL);
				}
				break;
			case T_CHUNK:
				if (h.test == test && h.index < XFER_CHUNKS && !bitGet(gAcked, h.index)) {
					static u8 expect[CHUNK_DATA];
					size_t size = chunkSize(h.index);
					chunkFill(h.index, expect, size);
					if (n == sizeof(Hdr) + size && !memcmp(gPacket + sizeof(Hdr), expect, size))
						bitSet(gAcked, h.index);
					else
						bad++;
				}
				break;
			case T_POLL:
				if (h.test == test) {
					static u8 b[sizeof(Hdr) + 4 + sizeof(gAcked)];
					Hdr r = { T_ACKMAP, test, h.round, 0 };
					memcpy(b, &r, sizeof(r));
					memcpy(b + sizeof(r), &bad, 4);
					memcpy(b + sizeof(r) + 4, gAcked, sizeof(gAcked));
					sendPacket(UDS_HOST_NETWORKNODEID, b, sizeof(b), NULL);
				}
				break;
			case T_RESULTS:
				gPacket[n < sizeof(gPacket) ? n : sizeof(gPacket) - 1] = 0;
				consoleClear();
				printf("Results:\n\n%s\nSTART: quit\n", (const char*)gPacket + sizeof(Hdr));
				saveResults((const char*)gPacket + sizeof(Hdr), "joined");
				done = true;
				break;
			}
		}
		svcSleepThread(200000);
	}
	while (done && aptMainLoop() && !startPressed())
		gspWaitForVBlank();
	udsDisconnectNetwork();
	udsUnbind(&gBind);
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);
	APT_CheckNew3DS(&gIsNew);
	if (gIsNew)
		osSetSpeedupEnable(true);
	printf("TMN3DS local wireless speed test (%s)\n\nA: host   B: join   START: quit\n", gIsNew ? "New 3DS" : "Old 3DS");
	if (R_FAILED(udsInit(SHAREDMEM, NULL))) {
		printf("\nudsInit failed (wireless off?).\nSTART: quit\n");
		while (aptMainLoop() && !startPressed())
			gspWaitForVBlank();
		gfxExit();
		return 0;
	}
	while (aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown();
		if (down & KEY_START)
			break;
		if (down & (KEY_A | KEY_B)) {
			consoleClear();
			if (down & KEY_A)
				host();
			else
				client();
			break;
		}
		gspWaitForVBlank();
	}
	udsExit();
	gfxExit();
	return 0;
}
