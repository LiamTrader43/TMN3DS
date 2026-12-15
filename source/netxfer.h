// One block of data sent from one console to another over the local wireless, whatever's lost on the way: the sender
// sends its pieces, the receiver says now and then which ones it has, the sender sends again the ones it hasn't. For a
// joining player's copy of the game (snapshot.h): a few megabytes while the host waits.
//
// No 3DS calls in here (the link is the caller's, as netplay.h's): the PC test runs it over a link that loses, delays,
// repeats and reorders packets. The caller reads the link and gives each packet to netXferTake (it says whether the
// packet was this transfer's); netXferPump sends what's due.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "netplay.h"

#define NETXFER_MAGIC  0x584E4D54u // "TMNX"
#define NETXFER_CHUNK  1400        // bytes a piece (a packet: 1478 at most)
#define NETXFER_MAX    (11000u * NETXFER_CHUNK) // (the most one can be: the receiver's list of pieces fits one packet)

// The sender reads its data as it goes (it's not copied first); the receiver gets each piece as it comes, in any order
typedef size_t (*NetXferRead)(void* ctx, size_t at, void* out, size_t size);
typedef bool (*NetXferWrite)(void* ctx, size_t at, const void* data, size_t size);

typedef struct {
	NetLink      link;
	uint32_t     id;       // (both sides': packets of another transfer are left for the caller)
	size_t       size;
	uint32_t     chunks;
	bool         sender;
	NetXferRead  read;
	NetXferWrite write;
	void*        ctx;
	uint8_t*     have;     // a bit a piece: the receiver's got, the sender's been told it's got
	uint32_t     count;    // (how many: all = done)
	uint32_t     next;     // (the sender: the next piece it looks at)
	uint32_t     passStartMs, ackMs, lastAckMs, nowMs;
	bool         passDone; // (the sender's been through every piece not had since the last list: waits for the next)
	bool         failed;   // (the write said no, or out of memory)
	uint32_t     sent, resent, got, dupes; // (for logs and tests)
} NetXfer;

bool netXferStartSend(NetXfer* x, const NetLink* link, uint32_t id, size_t size, NetXferRead read, void* ctx);
bool netXferStartRecv(NetXfer* x, const NetLink* link, uint32_t id, size_t size, NetXferWrite write, void* ctx);
void netXferFree(NetXfer* x);
// A packet the caller read: true if it was this transfer's (then taken)
bool netXferTake(NetXfer* x, const uint8_t* buf, size_t size, uint32_t nowMs);
// What's due: the sender's pieces (at most `budget` packets), the receiver's list now and then
void netXferPump(NetXfer* x, uint32_t nowMs, int budget);
// The receiver: every piece in. The sender: told so.
bool netXferDone(const NetXfer* x);
