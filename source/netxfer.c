// A block of data sent over the local wireless, whatever's lost: see netxfer.h.
//
// Packets: magic u32, id u32, kind u8, pad u8, len u16, index u32, then len bytes.
//   PIECE (sender): index = the piece's number, its bytes.
//   LIST (receiver): index = how many pieces it has, a bit for each piece (it has it).
// The sender goes through the pieces it hasn't been told are there, sending each once, then waits for the receiver's next
// list (or a while, the list lost) and goes through what's still missing again.
#include "netxfer.h"

#include <stdlib.h>
#include <string.h>

enum { KIND_PIECE = 1, KIND_LIST = 2 };
#define HEADER       16
#define LIST_EVERY   30  // ms between the receiver's lists
#define PASS_WAIT    150 // ms the sender waits after a pass for a newer list before going again anyway
#define PACKET_MAX   (HEADER + NETXFER_CHUNK)

static void put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
static void put16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }
static uint32_t get32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t get16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }

static bool hasPiece(const NetXfer* x, uint32_t i) { return x->have[i >> 3] & (1u << (i & 7)); }

static size_t pieceSize(const NetXfer* x, uint32_t i)
{
	size_t at = (size_t)i * NETXFER_CHUNK;
	return x->size - at < NETXFER_CHUNK ? x->size - at : NETXFER_CHUNK;
}

static bool start(NetXfer* x, const NetLink* link, uint32_t id, size_t size)
{
	memset(x, 0, sizeof(*x));
	if (size > NETXFER_MAX)
		return false;
	x->link = *link;
	x->id = id;
	x->size = size;
	x->chunks = (uint32_t)((size + NETXFER_CHUNK - 1) / NETXFER_CHUNK);
	x->have = calloc((x->chunks + 7) / 8 + 1, 1);
	return x->have != NULL;
}

bool netXferStartSend(NetXfer* x, const NetLink* link, uint32_t id, size_t size, NetXferRead read, void* ctx)
{
	if (!start(x, link, id, size))
		return false;
	x->sender = true;
	x->read = read;
	x->ctx = ctx;
	return true;
}

bool netXferStartRecv(NetXfer* x, const NetLink* link, uint32_t id, size_t size, NetXferWrite write, void* ctx)
{
	if (!start(x, link, id, size))
		return false;
	x->write = write;
	x->ctx = ctx;
	return true;
}

void netXferFree(NetXfer* x)
{
	free(x->have);
	x->have = NULL;
}

bool netXferDone(const NetXfer* x) { return x->have && x->count == x->chunks && !x->failed; }

static void header(uint8_t* p, const NetXfer* x, int kind, size_t len, uint32_t index)
{
	put32(p, NETXFER_MAGIC);
	put32(p + 4, x->id);
	p[8] = (uint8_t)kind;
	p[9] = 0;
	put16(p + 10, (uint16_t)len);
	put32(p + 12, index);
}

bool netXferTake(NetXfer* x, const uint8_t* buf, size_t size, uint32_t nowMs)
{
	if (!x->have || size < HEADER || get32(buf) != NETXFER_MAGIC || get32(buf + 4) != x->id)
		return false;
	x->nowMs = nowMs;
	int kind = buf[8];
	size_t len = get16(buf + 10);
	uint32_t index = get32(buf + 12);
	if (len > size - HEADER)
		return true; // (cut short: ours, but nothing in it)
	if (kind == KIND_PIECE && !x->sender) {
		if (index >= x->chunks || len != pieceSize(x, index))
			return true;
		if (hasPiece(x, index)) {
			x->dupes++;
			return true;
		}
		if (!x->write(x->ctx, (size_t)index * NETXFER_CHUNK, buf + HEADER, len)) {
			x->failed = true;
			return true;
		}
		x->have[index >> 3] |= (uint8_t)(1u << (index & 7));
		x->count++;
		x->got++;
	} else if (kind == KIND_LIST && x->sender) {
		size_t bytes = (x->chunks + 7) / 8;
		if (len < bytes)
			return true;
		uint32_t count = 0;
		for (size_t i = 0; i < bytes; i++) {
			x->have[i] |= buf[HEADER + i];
			for (uint8_t b = x->have[i]; b; b &= (uint8_t)(b - 1))
				count++;
		}
		x->count = count;
		x->lastAckMs = nowMs;
		x->ackMs = nowMs | 1;
	}
	return true;
}

void netXferPump(NetXfer* x, uint32_t nowMs, int budget)
{
	if (!x->have || x->failed)
		return;
	x->nowMs = nowMs;
	static uint8_t packet[PACKET_MAX];
	if (!x->sender) {
		// The list: now and then while pieces come, and on after they're all in (the sender's to hear it)
		if (x->lastAckMs && nowMs - x->lastAckMs < LIST_EVERY)
			return;
		size_t bytes = (x->chunks + 7) / 8;
		header(packet, x, KIND_LIST, bytes, x->count);
		memcpy(packet + HEADER, x->have, bytes);
		x->link.send(x->link.ctx, packet, HEADER + bytes);
		x->lastAckMs = nowMs | 1;
		return;
	}
	if (x->count == x->chunks)
		return;
	if (x->passDone) {
		// (a new pass once the receiver's said what it has since the last ended, or it's been a while)
		bool newer = x->ackMs && (int32_t)(x->lastAckMs - x->passStartMs) > 0;
		if (!newer && nowMs - x->passStartMs < PASS_WAIT)
			return;
		x->passDone = false;
		x->next = 0;
	}
	for (int sent = 0; sent < budget && x->next < x->chunks; x->next++) {
		uint32_t i = x->next;
		if (hasPiece(x, i))
			continue;
		size_t n = pieceSize(x, i);
		if (x->read(x->ctx, (size_t)i * NETXFER_CHUNK, packet + HEADER, n) != n) {
			x->failed = true;
			return;
		}
		header(packet, x, KIND_PIECE, n, i);
		x->link.send(x->link.ctx, packet, HEADER + n);
		if (x->passStartMs) // (not the first pass: it was lost)
			x->resent++;
		x->sent++;
		sent++;
	}
	if (x->next >= x->chunks) {
		x->passDone = true;
		x->passStartMs = nowMs | 1; // (the pass's end: a list after it says what's still missing)
	}
}
