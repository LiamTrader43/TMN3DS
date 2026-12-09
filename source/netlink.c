#include "netlink.h"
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

void netlinkLeave(void)
{
	if (!N.inNetwork)
		return;
	if (N.host)
		udsDestroyNetwork();
	else
		udsDisconnectNetwork();
	udsUnbind(&N.bind);
	N.inNetwork = N.host = false;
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

static void linkSend(void* ctx, const void* data, size_t size)
{
	(void)ctx;
	if (N.inNetwork)
		udsSendTo(UDS_BROADCAST_NETWORKNODEID, DATA_CHANNEL, UDS_SENDFLAG_Default, data, size);
}

static size_t linkRecv(void* ctx, void* buf, size_t size)
{
	(void)ctx;
	if (!N.inNetwork)
		return 0;
	size_t got = 0;
	u16 from = 0;
	if (R_FAILED(udsPullPacket(&N.bind, buf, size, &got, &from)))
		return 0;
	return got;
}

NetLink netlinkLink(void) { return (NetLink){ NULL, linkSend, linkRecv }; }
