#include "netplay.h"
#include <string.h>

#define NET_PKT_INPUT 1
#define NET_PKT_QUIT  2
#define NET_FLAG_PRINT 1
#define NET_FLAG_DESYNC 2 // (a quit's: the games parted)

// A packet: the header, then its inputs (little-endian, packed; the 3DS and the PC test both are)
//   magic u32, type u8, player u8, count u8, flags u8, session u32, first u32, acks u32[NET_MAX_PLAYERS],
//   printFrame u32, print u32, inputs { held u32, down u32, cx s16, cy s16 }[count]
#define NET_HEADER_SIZE (4 + 4 + 4 + 4 + 4 * NET_MAX_PLAYERS + 4 + 4)
#define NET_INPUT_SIZE  12
#define NET_PACKET_MAX  (NET_HEADER_SIZE + NET_SEND_BACK * NET_INPUT_SIZE)

static void put32(uint8_t** p, uint32_t v) { memcpy(*p, &v, 4); *p += 4; }
static void put16(uint8_t** p, uint16_t v) { memcpy(*p, &v, 2); *p += 2; }
static uint32_t get32(const uint8_t** p) { uint32_t v; memcpy(&v, *p, 4); *p += 4; return v; }
static uint16_t get16(const uint8_t** p) { uint16_t v; memcpy(&v, *p, 2); *p += 2; return v; }

void netplaySetGame(Netplay* np, uint32_t game)
{
	memset(np->left, 0, sizeof(np->left));
	np->game = game;
}

void netplayStart(Netplay* np, const NetLink* link, uint32_t session, int local, int players, uint32_t nowMs)
{
	// (the game's, kept: its number, and who's left it, gone from this session's first frame)
	bool left[NET_MAX_PLAYERS];
	memcpy(left, np->left, sizeof(left));
	uint32_t game = np->game;
	memset(np, 0, sizeof(*np));
	memcpy(np->left, left, sizeof(left));
	np->game = game;
	np->link = *link;
	np->session = session;
	np->local = local;
	np->players = players > NET_MAX_PLAYERS ? NET_MAX_PLAYERS : players;
	np->desyncFrame = -1;
	np->nowMs = nowMs;
	for (int p = 0; p < NET_MAX_PLAYERS; p++) {
		np->have[p] = NET_INPUT_DELAY; // (the first frames' inputs: empty, on every console)
		np->lastHeardMs[p] = nowMs;
	}
}

bool netplayWantsLocal(const Netplay* np) { return np->have[np->local] <= np->frame + NET_INPUT_DELAY; }

void netplayAddLocal(Netplay* np, const NetInput* in)
{
	uint32_t f = np->have[np->local];
	np->in[np->local][f % NET_RING] = *in;
	np->have[np->local] = f + 1;
}

static void sendInputs(Netplay* np)
{
	uint8_t buf[NET_PACKET_MAX], *p = buf;
	uint32_t newest = np->have[np->local]; // (the frames below it)
	// From what the others have of ours (the oldest of them), at most NET_SEND_BACK back
	uint32_t from = newest;
	for (int q = 0; q < np->players; q++)
		if (q != np->local && np->acked[q] < from)
			from = np->acked[q];
	if (newest - from > NET_SEND_BACK)
		from = newest - NET_SEND_BACK;
	uint32_t count = newest - from;
	put32(&p, NET_MAGIC);
	*p++ = NET_PKT_INPUT;
	*p++ = (uint8_t)np->local;
	*p++ = (uint8_t)count;
	*p++ = np->printed ? NET_FLAG_PRINT : 0;
	put32(&p, np->session);
	put32(&p, from);
	for (int q = 0; q < NET_MAX_PLAYERS; q++)
		put32(&p, np->have[q]);
	put32(&p, np->lastPrintFrame);
	put32(&p, np->lastPrint);
	for (uint32_t f = from; f < newest; f++) {
		const NetInput* in = &np->in[np->local][f % NET_RING];
		put32(&p, in->held);
		put32(&p, in->down);
		put16(&p, (uint16_t)in->cx);
		put16(&p, (uint16_t)in->cy);
	}
	np->link.send(np->link.ctx, buf, (size_t)(p - buf));
	np->packetsOut++;
}

// A fingerprint, ours or another's: compared once both are in (not a player's that's left the game, for its frames
// after it left: its game went on its own way there)
static void comparePrint(Netplay* np, int from, uint32_t frame, uint32_t print)
{
	if (from >= 0 && !netplayIn(np, from, frame))
		return;
	for (int i = 0; i < NET_PRINT_RING; i++) {
		if (from < 0) { // (ours: against the others' for that frame)
			for (int q = 0; q < np->players; q++)
				if (q != np->local && netplayIn(np, q, frame) && np->theirs[q][i].set && np->theirs[q][i].frame == frame &&
				    np->theirs[q][i].print != print && (np->desyncFrame < 0 || frame < (uint32_t)np->desyncFrame))
					np->desyncFrame = frame;
		} else if (np->prints[i].set && np->prints[i].frame == frame && np->prints[i].print != print &&
		           (np->desyncFrame < 0 || frame < (uint32_t)np->desyncFrame)) {
			np->desyncFrame = frame;
		}
	}
}

static void receive(Netplay* np, const uint8_t* buf, size_t size)
{
	const uint8_t* p = buf;
	if (size < NET_HEADER_SIZE || get32(&p) != NET_MAGIC) {
		np->dropped++;
		return;
	}
	int type = *p++, from = *p++;
	uint32_t count = *p++, flags = *p++;
	uint32_t session = get32(&p);
	// (a quit: for the whole game, whatever load the console was in; its number where an input packet has its first)
	if (type == NET_PKT_QUIT && from >= 0 && from < np->players && from != np->local && get32(&p) == np->game) {
		np->quit[from] = true;
		np->quitDesync |= (flags & NET_FLAG_DESYNC) != 0;
		return;
	}
	if (from < 0 || from >= np->players || from == np->local || session != np->session) {
		np->dropped++;
		return;
	}
	np->packetsIn++;
	np->lastHeardMs[from] = np->nowMs;
	if (type != NET_PKT_INPUT || size < NET_HEADER_SIZE + count * NET_INPUT_SIZE)
		return;
	uint32_t first = get32(&p);
	uint32_t acks[NET_MAX_PLAYERS];
	for (int q = 0; q < NET_MAX_PLAYERS; q++)
		acks[q] = get32(&p);
	if (acks[np->local] > np->acked[from]) // (what it has of ours)
		np->acked[from] = acks[np->local];
	uint32_t printFrame = get32(&p), print = get32(&p);
	if (flags & NET_FLAG_PRINT) {
		int slot = (int)((printFrame / NET_PRINT_EVERY) % NET_PRINT_RING);
		np->theirs[from][slot].frame = printFrame;
		np->theirs[from][slot].print = print;
		np->theirs[from][slot].set = true;
		comparePrint(np, from, printFrame, print);
	}
	// Its inputs, the next ones we don't have only (older ones repeated: had already; a gap: can't be, it repeats enough)
	for (uint32_t k = 0; k < count; k++) {
		uint32_t f = first + k;
		NetInput in;
		in.held = get32(&p);
		in.down = get32(&p);
		in.cx = (int16_t)get16(&p);
		in.cy = (int16_t)get16(&p);
		if (f != np->have[from] || f >= np->frame + NET_RING) // (not past what the ring holds: never, a console can't
			continue;                                       //  be that far ahead)
		np->in[from][f % NET_RING] = in;
		np->have[from] = f + 1;
	}
}

void netplayPump(Netplay* np, uint32_t nowMs)
{
	np->nowMs = nowMs;
	uint8_t buf[1500];
	for (int guard = 0; guard < 64; guard++) { // (everything waiting, a bounded number a frame)
		size_t n = np->link.recv(np->link.ctx, buf, sizeof(buf));
		if (!n)
			break;
		receive(np, buf, n);
	}
	sendInputs(np);
}

bool netplayIn(const Netplay* np, int player, uint32_t frame)
{
	return player >= 0 && player < np->players && (!np->left[player] || frame < np->until[player]);
}

bool netplayReady(const Netplay* np)
{
	for (int p = 0; p < np->players; p++)
		if (netplayIn(np, p, np->frame) && np->have[p] <= np->frame)
			return false;
	return true;
}

void netplayTake(Netplay* np, NetInput out[NET_MAX_PLAYERS])
{
	for (int p = 0; p < NET_MAX_PLAYERS; p++)
		out[p] = netplayIn(np, p, np->frame) ? np->in[p][np->frame % NET_RING] : (NetInput){ 0 };
	np->frame++;
}

void netplayRejoin(Netplay* np, int player)
{
	if (player < 0 || player >= NET_MAX_PLAYERS)
		return;
	np->left[player] = false;
	np->until[player] = 0;
	np->quit[player] = false;
}

void netplayDrop(Netplay* np, int player, uint32_t at)
{
	if (player < 0 || player >= np->players || player == np->local)
		return;
	uint32_t until = at < np->have[player] ? at : np->have[player]; // (frames it has no input here for: none of them)
	if (until < np->frame) // (the ones ticked already were)
		until = np->frame;
	if (!np->left[player] || until < np->until[player])
		np->until[player] = until;
	np->left[player] = true;
}

uint32_t netplayQuitters(const Netplay* np)
{
	uint32_t bits = 0;
	for (int p = 0; p < np->players; p++)
		if (p != np->local && np->quit[p] && !np->left[p])
			bits |= 1u << p;
	return bits;
}

uint32_t netplaySilent(const Netplay* np, uint32_t ms)
{
	uint32_t bits = 0;
	for (int p = 0; p < np->players; p++)
		if (p != np->local && !np->left[p] && np->nowMs - np->lastHeardMs[p] > ms)
			bits |= 1u << p;
	return bits;
}

int netplayCount(const Netplay* np)
{
	int n = 0;
	for (int p = 0; p < np->players; p++)
		n += !np->left[p];
	return n;
}

void netplayPrint(Netplay* np, uint32_t frame, uint32_t print)
{
	int slot = (int)((frame / NET_PRINT_EVERY) % NET_PRINT_RING);
	np->prints[slot].frame = frame;
	np->prints[slot].print = print;
	np->prints[slot].set = true;
	np->lastPrintFrame = frame;
	np->lastPrint = print;
	np->printed = true;
	comparePrint(np, -1, frame, print);
}

uint32_t netplaySilentMs(const Netplay* np)
{
	uint32_t most = 0;
	for (int p = 0; p < np->players; p++)
		if (p != np->local && !np->left[p] && np->nowMs - np->lastHeardMs[p] > most)
			most = np->nowMs - np->lastHeardMs[p];
	return most;
}

void netplaySendQuit(Netplay* np)
{
	uint8_t buf[NET_HEADER_SIZE] = { 0 }, *p = buf;
	put32(&p, NET_MAGIC);
	*p++ = NET_PKT_QUIT;
	*p++ = (uint8_t)np->local;
	*p++ = 0;
	*p++ = np->desyncFrame >= 0 || np->quitDesync ? NET_FLAG_DESYNC : 0;
	put32(&p, np->session);
	put32(&p, np->game);
	for (int i = 0; i < 4; i++) // (lost ones: said again)
		np->link.send(np->link.ctx, buf, sizeof(buf));
}

bool netplayPeerQuit(const Netplay* np) { return netplayQuitters(np) != 0; }

bool netplayPeerQuitDesync(const Netplay* np) { return np->quitDesync; }
