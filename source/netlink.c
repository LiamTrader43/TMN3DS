#include "netlink.h"
#include "playlog.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WLANCOMM_ID  0x544D4E33u // ("TMN3": the port's own, its networks only found by it)
#define DATA_CHANNEL 1
#define RECV_BUFFER  UDS_DEFAULT_RECVBUFSIZE
static const char kPassphrase[] = "TMN3DS local co-op 1";

static struct {
	bool               on, inNetwork, host;
	udsBindContext     bind;
	udsNetworkScanInfo found[NETLINK_MAX_FOUND]; // (the last scan's)
	int                foundCount;
	u16                peer, loggedPeer; // (peerNode's: the other 3DS's node, and the last one the log was told)
	u64                peerAt;           // (when peer was looked up)
} N;

bool netlinkInit(void)
{
	if (N.on)
		return true;
	// (the shared memory a little more than the one receive buffer, page aligned)
	N.on = R_SUCCEEDED(udsInit(0x3000, NULL));
	return N.on;
}

void netlinkExit(void)
{
	netlinkLeave();
	if (N.on)
		udsExit();
	N.on = false;
}

bool netlinkHost(const void* appdata, size_t size)
{
	if (!N.on)
		return false;
	netlinkLeave();
	udsNetworkStruct network;
	udsGenerateDefaultNetworkStruct(&network, WLANCOMM_ID, 0, NET_MAX_PLAYERS);
	if (R_FAILED(udsCreateNetwork(&network, kPassphrase, sizeof(kPassphrase), &N.bind, DATA_CHANNEL, RECV_BUFFER)))
		return false;
	N.inNetwork = N.host = true;
	if (appdata && size && R_FAILED(udsSetApplicationData(appdata, size > NETLINK_APPDATA ? NETLINK_APPDATA : size))) {
		netlinkLeave();
		return false;
	}
	return true;
}

bool netlinkSetAppdata(const void* appdata, size_t size)
{
	return N.inNetwork && N.host && R_SUCCEEDED(udsSetApplicationData(appdata, size > NETLINK_APPDATA ? NETLINK_APPDATA : size));
}

void netlinkEject(void)
{
	if (N.inNetwork && N.host)
		udsEjectClient(UDS_BROADCAST_NETWORKNODEID);
}

int netlinkScan(NetFound* out, int max)
{
	N.foundCount = 0;
	if (!N.on || N.inNetwork)
		return 0;
	size_t bufSize = 0x4000;
	void* buf = malloc(bufSize);
	if (!buf)
		return 0;
	udsNetworkScanInfo* networks = NULL;
	size_t total = 0;
	memset(buf, 0, bufSize);
	Result r = udsScanBeacons(buf, bufSize, &networks, &total, WLANCOMM_ID, 0, NULL, false);
	free(buf);
	if (R_FAILED(r) || !networks)
		return 0;
	for (size_t i = 0; i < total && N.foundCount < NETLINK_MAX_FOUND && N.foundCount < max; i++) {
		N.found[N.foundCount] = networks[i];
		NetFound* f = &out[N.foundCount];
		memset(f, 0, sizeof(*f));
		if (udsCheckNodeInfoInitialized(&networks[i].nodes[0]))
			udsGetNodeInfoUsername(&networks[i].nodes[0], f->host);
		if (!f->host[0])
			snprintf(f->host, sizeof(f->host), "3DS");
		size_t got = 0;
		if (R_SUCCEEDED(udsGetNetworkStructApplicationData(&networks[i].network, f->appdata, sizeof(f->appdata), &got)))
			f->appdataSize = got;
		N.foundCount++;
	}
	free(networks);
	return N.foundCount;
}

bool netlinkJoin(int index)
{
	if (!N.on || index < 0 || index >= N.foundCount)
		return false;
	netlinkLeave();
	for (int tries = 0; tries < 5; tries++) // (the example's way: a join can fail once or twice)
		if (R_SUCCEEDED(udsConnectNetwork(&N.found[index].network, kPassphrase, sizeof(kPassphrase), &N.bind,
		                                  UDS_BROADCAST_NETWORKNODEID, UDSCONTYPE_Client, DATA_CHANNEL, RECV_BUFFER))) {
			N.inNetwork = true;
			N.host = false;
			return true;
		}
	return false;
}

static void stashClear(void);

void netlinkLeave(void)
{
	stashClear(); // (what was kept: the network's that's gone)
	if (!N.inNetwork)
		return;
	if (N.host)
		udsDestroyNetwork();
	else
		udsDisconnectNetwork();
	udsUnbind(&N.bind);
	N.inNetwork = N.host = false;
	N.peer = N.loggedPeer = 0; // (the next network's own)
}

bool netlinkIsHost(void) { return N.inNetwork && N.host; }

int netlinkOthers(void)
{
	if (!N.inNetwork)
		return -1;
	udsConnectionStatus st;
	if (R_FAILED(udsGetConnectionStatus(&st)))
		return -1;
	// (a client whose host is gone: no nodes left, or the host's bit gone)
	if (!N.host && (st.total_nodes == 0 || !(st.node_bitmask & 1)))
		return -1;
	return st.total_nodes > 0 ? st.total_nodes - 1 : 0;
}

void netlinkOwnName(char* out, size_t size)
{
	udsNodeInfo info;
	char name[32] = "";
	if (R_SUCCEEDED(udsGenerateNodeInfo(&info, NULL)))
		udsGetNodeInfoUsername(&info, name);
	snprintf(out, size, "%s", name[0] ? name : "3DS");
}

// The other 3DS's node, the packets' destination: a packet sent to one node is acknowledged and sent again by the
// wireless hardware when it's lost, a broadcast isn't (at a distance the broadcasts got lost, each a hitch in the game
// while the next packet brought the inputs again). The network has two nodes at most (NET_MAX_PLAYERS): a client's
// other is the host (node 1); the host's is the one other node connected, looked up again now and then (a new client
// can get another node). 0: none known (no one else here, or the status unreadable).
static u16 peerNode(void)
{
	if (!N.host)
		return UDS_HOST_NETWORKNODEID;
	u64 now = osGetTime();
	if (N.peer && now - N.peerAt < 100)
		return N.peer;
	N.peerAt = now;
	N.peer = 0;
	udsConnectionStatus st;
	if (R_SUCCEEDED(udsGetConnectionStatus(&st)))
		for (int k = 0; k < UDS_MAXNODES; k++)
			if ((st.node_bitmask & (1u << k)) && k + 1 != st.cur_NetworkNodeID) {
				N.peer = (u16)(k + 1);
				break;
			}
	return N.peer;
}

static void linkSend(void* ctx, const void* data, size_t size)
{
	(void)ctx;
	if (!N.inNetwork)
		return;
	u16 to = peerNode();
	if (to != N.loggedPeer) { // (for the log: who the packets go to, when that changes)
		N.loggedPeer = to;
		if (to)
			playlogNote("link: sending to node %u", (unsigned)to);
		else
			playlogNote("link: no other node, broadcasting");
	}
	if (to && !UDS_CHECK_SENDTO_FATALERROR(udsSendTo(to, DATA_CHANNEL, UDS_SENDFLAG_Default, data, size)))
		return;
	N.peer = 0; // (none, or it failed: this one broadcast, the node looked up again next time)
	udsSendTo(UDS_BROADCAST_NETWORKNODEID, DATA_CHANNEL, UDS_SENDFLAG_Default, data, size);
}

// The packets read for another link than the one reading (by their magic), kept for it; the oldest go when it's full
#define STASH 48
static struct {
	uint8_t  data[STASH][UDS_DATAFRAME_MAXSIZE];
	uint16_t size[STASH];
	int      head, count;
} gStash;

static void stashClear(void) { gStash.head = gStash.count = 0; }

static uint32_t magicOf(const uint8_t* p, size_t n)
{
	uint32_t m = 0;
	if (n >= 4)
		memcpy(&m, p, 4);
	return m;
}

static size_t linkRecv(void* ctx, void* buf, size_t size)
{
	uint32_t want = (uint32_t)(uintptr_t)ctx;
	// (one kept for this link: the oldest first)
	for (int i = 0; i < gStash.count; i++) {
		int k = (gStash.head + i) % STASH;
		if (magicOf(gStash.data[k], gStash.size[k]) != want)
			continue;
		size_t n = gStash.size[k] < size ? gStash.size[k] : size;
		memcpy(buf, gStash.data[k], n);
		for (int j = i; j > 0; j--) { // (taken out: the ones before it move up one)
			int to = (gStash.head + j) % STASH, from = (gStash.head + j - 1) % STASH;
			memcpy(gStash.data[to], gStash.data[from], gStash.size[from]);
			gStash.size[to] = gStash.size[from];
		}
		gStash.head = (gStash.head + 1) % STASH;
		gStash.count--;
		return n;
	}
	if (!N.inNetwork)
		return 0;
	static uint8_t pkt[UDS_DATAFRAME_MAXSIZE];
	for (;;) {
		size_t got = 0;
		u16 from = 0;
		if (R_FAILED(udsPullPacket(&N.bind, pkt, sizeof(pkt), &got, &from)) || !got)
			return 0;
		if (magicOf(pkt, got) == want) {
			size_t n = got < size ? got : size;
			memcpy(buf, pkt, n);
			return n;
		}
		if (gStash.count == STASH) { // (full: the oldest gone)
			gStash.head = (gStash.head + 1) % STASH;
			gStash.count--;
		}
		int k = (gStash.head + gStash.count++) % STASH;
		memcpy(gStash.data[k], pkt, got);
		gStash.size[k] = (uint16_t)got;
	}
}

NetLink netlinkLinkFor(uint32_t magic) { return (NetLink){ (void*)(uintptr_t)magic, linkSend, linkRecv }; }
