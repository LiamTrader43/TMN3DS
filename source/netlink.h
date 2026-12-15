// The 3DS's local wireless (UDS, the system's local play) for co-op: one 3DS hosts a network, the other finds it and
// joins; a packet sent goes to every other 3DS in it, as netplay.c's NetLink. The network's beacon carries a little of
// the host's (its game's version, for the joining 3DS's list).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "netplay.h"

#define NETLINK_MAX_FOUND 8
#define NETLINK_APPDATA   64 // (the beacon's bytes of the host's own: udsSetApplicationData allows 200)

// A network found nearby: its host's name (the 3DS's profile name) and what it put in its beacon
typedef struct {
	char    host[32];
	uint8_t appdata[NETLINK_APPDATA];
	size_t  appdataSize;
} NetFound;

bool netlinkInit(void);  // the local wireless on (false: it can't be: wireless off, or no access to it)
void netlinkExit(void);
// Hosting: a network for the host and one other 3DS, its beacon's appdata
bool netlinkHost(const void* appdata, size_t size);
// The networks nearby (a scan takes a moment); then joining one of the last scan's
int  netlinkScan(NetFound* out, int max);
bool netlinkJoin(int index);
void netlinkLeave(void); // (the network gone, or left)
// The host's: its beacon's appdata changed, and every other 3DS put out of its network
bool netlinkSetAppdata(const void* appdata, size_t size);
void netlinkEject(void);
bool netlinkIsHost(void);
int  netlinkOthers(void); // the other 3DSes connected now (-1: not in a network any more)
// This 3DS's name in the network (its profile name)
void netlinkOwnName(char* out, size_t size);
// Its packets: to every other 3DS in the network, and the next one waiting. Each kind of packet has its own link (by
// its first four bytes, its magic): the lockstep's, the party's, a joining player's transfer, all read at once, each
// getting only its own (the others' kept for them a while).
NetLink netlinkLinkFor(uint32_t magic);
