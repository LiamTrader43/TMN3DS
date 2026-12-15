// The running game's state, registered as regions, described, copied and applied with its pointers fixed: see
// snapshot.h.
#include "snapshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include <malloc.h>
#endif

#if defined(SNAP_NO_TYPES)
const SnapType gSnapTypes[] = { { "", 0, NULL, 0 } };
const int      gSnapTypeCount = 0;
#elif defined(SNAP_TYPES_FILE)
#include SNAP_TYPES_FILE
#elif defined(__3DS__)
#include "snaptypes_3ds.inc"
#else
#include "../tools/scene_test/snaptypes_pc.inc"
#endif

enum { R_STATIC = 1, R_HEAP, R_ASSET };

typedef struct {
	uintptr_t   addr;  // this copy's
	uintptr_t   host;  // (applying) the host's
	uint32_t    size;  // bytes
	uint32_t    count; // elements
	int16_t     type;  // gSnapTypes index, SNAP_TYPE_RAW or SNAP_TYPE_PTRS
	uint8_t     kind;
	bool        live;
	bool        ownName;
	bool        linear; // (a heap block in the linear heap)
	uint8_t     tag;    // (snapSetTag's when registered)
	const char* name; // statics: the variable; assets: the key
} Region;

static struct {
	Region*     r;
	int         count, cap;
	int*        hash; // (addr -> region index + 1, open addressing; heap and assets only; -1: a removed one)
	int         hashCap, hashUsed;
	int*        freeSlots; // (removed regions' places, taken first)
	int         freeCount, freeCap;
	uintptr_t   imageLo, imageHi;
	void*       (*linearAlloc)(size_t size);
	void        (*linearFree)(void* p);
	char        regError[160];
	char        error[512];
	uint8_t     tag; // (given to the regions registered from now on)
	// (applying)
	int*        copied;   // the regions whose bytes come, in order
	size_t*     copiedAt; // each one's start in the bytes
	int         copiedCount;
	size_t      copiedTotal;
	int         pointersFixed, pointersMoved, pointersKept, errors;
	bool        applying; // (this copy's own heap blocks gone: the state's the host's, or nothing, till it's all in)
	uint8_t*    kept;     // (this copy's statics without pointers as they were: snapApplyAbort puts them back)
	size_t      keptSize;
} S;

// ---- Types ----

static int typeIndex(const char* name, size_t elemSize)
{
	size_t n = strlen(name);
	if (n && name[n - 1] == '*')
		return SNAP_TYPE_PTRS;
	// (the last ones asked for, by the name's address: every call site passes its own literal)
	static struct {
		const char* name;
		int         index;
	} cache[64];
	unsigned slot = (unsigned)(((uintptr_t)name >> 2) % 64);
	if (cache[slot].name == name)
		return cache[slot].index;
	int found = SNAP_TYPE_RAW;
	for (int i = 0; i < gSnapTypeCount; i++)
		if (!strcmp(gSnapTypes[i].name, name)) {
			found = i;
			break;
		}
	if (found == SNAP_TYPE_RAW) {
		if (!S.regError[0])
			snprintf(S.regError, sizeof(S.regError), "type %s isn't in the snapshot's type table (run tools/snapshot/gen_snaptypes.py)", name);
	} else if (gSnapTypes[found].size != elemSize) {
		if (!S.regError[0])
			snprintf(S.regError, sizeof(S.regError), "type %s is %u bytes, the snapshot's type table says %u (run tools/snapshot/gen_snaptypes.py)",
			         name, (unsigned)elemSize, (unsigned)gSnapTypes[found].size);
		found = SNAP_TYPE_RAW;
	}
	cache[slot].name = name;
	cache[slot].index = found;
	return found;
}

static const char* typeName(int type)
{
	return type >= 0 ? gSnapTypes[type].name : type == SNAP_TYPE_PTRS ? "*" : "raw";
}

static int typeByName(const char* name)
{
	if (!strcmp(name, "*"))
		return SNAP_TYPE_PTRS;
	if (!strcmp(name, "raw"))
		return SNAP_TYPE_RAW;
	for (int i = 0; i < gSnapTypeCount; i++)
		if (!strcmp(gSnapTypes[i].name, name))
			return i;
	return -100;
}

// ---- Regions ----

static unsigned hashOf(uintptr_t a) { return (unsigned)((a >> 3) * 2654435761u); }

static void hashPut(uintptr_t addr, int index);

static void hashGrow(void)
{
	int* old = S.hash;
	int oldCap = S.hashCap, live = 0;
	for (int i = 0; i < oldCap; i++)
		live += old[i] > 0;
	// (bigger only when it's the live ones filling it, not the removed ones' marks)
	S.hashCap = !S.hashCap ? 1024 : live * 4 > S.hashCap ? S.hashCap * 2 : S.hashCap;
	S.hash = calloc((size_t)S.hashCap, sizeof(int));
	S.hashUsed = 0;
	for (int i = 0; i < oldCap; i++)
		if (old[i] > 0 && S.r[old[i] - 1].live && S.r[old[i] - 1].kind != R_STATIC)
			hashPut(S.r[old[i] - 1].addr, old[i] - 1);
	free(old);
}

static void hashPut(uintptr_t addr, int index)
{
	if ((S.hashUsed + 1) * 2 > S.hashCap)
		hashGrow();
	unsigned m = (unsigned)S.hashCap - 1;
	for (unsigned h = hashOf(addr) & m;; h = (h + 1) & m)
		if (S.hash[h] <= 0) {
			S.hash[h] = index + 1;
			S.hashUsed++;
			return;
		}
}

// (the slot holding the live region at addr, or -1)
static int hashFind(uintptr_t addr)
{
	if (!S.hashCap)
		return -1;
	unsigned m = (unsigned)S.hashCap - 1;
	for (unsigned h = hashOf(addr) & m;; h = (h + 1) & m) {
		if (S.hash[h] == 0)
			return -1;
		if (S.hash[h] > 0) {
			Region* r = &S.r[S.hash[h] - 1];
			if (r->live && r->kind != R_STATIC && r->addr == addr)
				return (int)h;
		}
	}
}

static void regionRemoveSlot(int h)
{
	Region* r = &S.r[S.hash[h] - 1];
	if (r->ownName)
		free((void*)r->name);
	r->live = false;
	r->name = NULL;
	r->ownName = false;
	r->addr = 0;
	S.hash[h] = -1; // (a tombstone: the probe goes on past it)
	if (S.freeCount == S.freeCap) {
		int cap = S.freeCap ? S.freeCap * 2 : 256;
		int* f = realloc(S.freeSlots, sizeof(int) * (size_t)cap);
		if (!f)
			return;
		S.freeSlots = f;
		S.freeCap = cap;
	}
	S.freeSlots[S.freeCount++] = (int)(r - S.r);
}

static Region* regionAdd(void)
{
	// (a removed region's place first: the table doesn't grow with every block a stage makes and frees)
	while (S.freeCount > 0) {
		Region* r = &S.r[S.freeSlots[--S.freeCount]];
		if (!r->live) {
			memset(r, 0, sizeof(*r));
			return r;
		}
	}
	if (S.count == S.cap) {
		int cap = S.cap ? S.cap * 2 : 1024;
		Region* r = realloc(S.r, sizeof(Region) * (size_t)cap);
		if (!r)
			return NULL;
		S.r = r;
		S.cap = cap;
	}
	Region* r = &S.r[S.count++];
	memset(r, 0, sizeof(*r));
	return r;
}

static void regionTrack(void* p, size_t size, size_t count, int type, uint8_t kind, const char* name, bool copyName)
{
	if (!p)
		return;
	int h = hashFind((uintptr_t)p);
	if (h >= 0)
		regionRemoveSlot(h);
	Region* r = regionAdd();
	if (!r) {
		snprintf(S.regError, sizeof(S.regError), "out of memory for the snapshot's regions");
		return;
	}
	r->addr = (uintptr_t)p;
	r->size = (uint32_t)size;
	r->count = (uint32_t)count;
	r->type = (int16_t)type;
	r->kind = kind;
	r->live = true;
	r->tag = S.tag;
	if (name && copyName) {
		size_t n = strlen(name) + 1;
		char* c = malloc(n);
		if (c)
			memcpy(c, name, n);
		r->name = c;
		r->ownName = c != NULL;
	} else
		r->name = name;
	hashPut(r->addr, (int)(r - S.r));
}

void snapStatic(const char* name, void* p, size_t size, size_t elemSize, const char* type)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_STATIC && S.r[i].addr == (uintptr_t)p)
			return; // (registered already)
	Region* r = regionAdd();
	if (!r)
		return;
	r->addr = (uintptr_t)p;
	r->size = (uint32_t)size;
	r->count = (uint32_t)(elemSize ? size / elemSize : 1);
	r->type = (int16_t)typeIndex(type, elemSize);
	r->kind = R_STATIC;
	r->live = true;
	r->name = name;
}

void snapTrack(void* p, size_t count, size_t elemSize, const char* type)
{
	regionTrack(p, count * elemSize, count, typeIndex(type, elemSize), R_HEAP, NULL, false);
}

void snapTrackLinear(void* p, size_t count, size_t elemSize, const char* type)
{
	snapTrack(p, count, elemSize, type);
	int h = p ? hashFind((uintptr_t)p) : -1;
	if (h >= 0)
		S.r[S.hash[h] - 1].linear = true;
}

void snapSetLinear(void* (*alloc)(size_t size), void (*release)(void* p))
{
	S.linearAlloc = alloc;
	S.linearFree = release;
}

void snapStaticForget(void* p)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_STATIC && S.r[i].addr == (uintptr_t)p) {
			S.r[i].live = false;
			S.r[i].addr = 0;
			S.r[i].name = NULL;
		}
}

void* snapCalloc(size_t count, size_t elemSize, const char* type)
{
	void* p = calloc(count ? count : 1, elemSize);
	if (p)
		snapTrack(p, count ? count : 1, elemSize, type);
	return p;
}

void* snapRealloc(void* p, size_t count, size_t elemSize, const char* type)
{
	size_t old = 0; // (the block's size before: what's past it is cleared, never stale bytes taken for pointers)
	if (p) {
		int h = hashFind((uintptr_t)p);
		old = h >= 0 ? S.r[S.hash[h] - 1].size : 0;
		snapUntrack(p);
	}
	size_t size = (count ? count : 1) * elemSize;
	void* q = realloc(p, size);
	if (q && size > old)
		memset((uint8_t*)q + old, 0, size - old);
	if (q)
		snapTrack(q, count ? count : 1, elemSize, type);
	else if (p)
		snapTrack(p, 0, elemSize, type); // (the old block stays: still registered, as nothing)
	return q;
}

void snapUntrack(void* p)
{
	int h = p ? hashFind((uintptr_t)p) : -1;
	if (h >= 0)
		regionRemoveSlot(h);
}

void snapFree(void* p)
{
	snapUntrack(p);
	free(p);
}

void snapAsset(const char* key, const void* p, size_t size)
{
	regionTrack((void*)p, size, 1, SNAP_TYPE_RAW, R_ASSET, key, true);
}

void snapAssetForget(const void* p) { snapUntrack((void*)p); }

void snapForgetHeap(void)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind != R_STATIC) {
			int h = hashFind(S.r[i].addr);
			if (h >= 0)
				regionRemoveSlot(h);
		}
}

uint8_t snapSetTag(uint8_t tag)
{
	uint8_t was = S.tag;
	S.tag = tag;
	return was;
}

void snapForgetTagged(uint8_t tag)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_HEAP && S.r[i].tag == tag) {
			int h = hashFind(S.r[i].addr);
			if (h >= 0)
				regionRemoveSlot(h);
		}
}

void snapSetImage(uintptr_t lo, uintptr_t hi)
{
	S.imageLo = lo;
	S.imageHi = hi;
}

const char* snapRegistrationError(void) { return S.regError[0] ? S.regError : NULL; }

// ---- Describing ----

void snapBufferFree(SnapBuffer* b)
{
	free(b->data);
	memset(b, 0, sizeof(*b));
}

static bool put(SnapBuffer* b, const void* p, size_t n)
{
	if (b->size + n > b->cap) {
		size_t cap = b->cap ? b->cap : 4096;
		while (cap < b->size + n)
			cap *= 2;
		uint8_t* d = realloc(b->data, cap);
		if (!d)
			return false;
		b->data = d;
		b->cap = cap;
	}
	memcpy(b->data + b->size, p, n);
	b->size += n;
	return true;
}

static bool putU32(SnapBuffer* b, uint32_t v) { return put(b, &v, 4); }

static bool putStr(SnapBuffer* b, const char* s)
{
	uint16_t n = (uint16_t)(s ? strlen(s) : 0);
	return put(b, &n, 2) && put(b, s ? s : "", n);
}

#define SNAP_MAGIC   0x31504E53u // "SNP1"
#define SNAP_VERSION 1

static bool copiedKind(uint8_t kind) { return kind == R_STATIC || kind == R_HEAP; }

// (the host's copied regions in the description's order, each one's start in the bytes: snapCopiedRead's)
static bool indexCopied(void)
{
	free(S.copied);
	free(S.copiedAt);
	S.copied = malloc(sizeof(int) * (size_t)(S.count ? S.count : 1));
	S.copiedAt = malloc(sizeof(size_t) * (size_t)(S.count ? S.count : 1));
	S.copiedCount = 0;
	S.copiedTotal = 0;
	if (!S.copied || !S.copiedAt)
		return false;
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && copiedKind(S.r[i].kind)) {
			S.copied[S.copiedCount] = i;
			S.copiedAt[S.copiedCount++] = S.copiedTotal;
			S.copiedTotal += S.r[i].size;
		}
	return true;
}

bool snapDescribe(SnapBuffer* out)
{
	if (!indexCopied())
		return false;
	int live = 0;
	for (int i = 0; i < S.count; i++)
		live += S.r[i].live;
	bool ok = putU32(out, SNAP_MAGIC) && putU32(out, SNAP_VERSION) && putU32(out, (uint32_t)sizeof(void*)) &&
	          putU32(out, (uint32_t)live);
	for (int i = 0; i < S.count && ok; i++) {
		const Region* r = &S.r[i];
		if (!r->live)
			continue;
		uint64_t addr = r->addr;
		uint8_t kind = (uint8_t)(r->kind | (r->linear ? 0x80 : 0));
		ok = put(out, &kind, 1) && putU32(out, r->size) && putU32(out, r->count) && put(out, &addr, 8) &&
		     putStr(out, typeName(r->type)) && putStr(out, r->name);
	}
	return ok;
}

size_t snapCopiedSize(void)
{
	size_t n = 0;
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && copiedKind(S.r[i].kind))
			n += S.r[i].size;
	return n;
}

// (the region holding `at` in the copied bytes' order)
static int copiedAt(size_t at)
{
	int lo = 0, hi = S.copiedCount - 1;
	while (lo < hi) {
		int mid = (lo + hi + 1) / 2;
		if (S.copiedAt[mid] <= at)
			lo = mid;
		else
			hi = mid - 1;
	}
	return lo;
}

size_t snapCopiedRead(size_t at, void* out, size_t size)
{
	if (at >= S.copiedTotal || !S.copiedCount)
		return 0;
	if (size > S.copiedTotal - at)
		size = S.copiedTotal - at;
	size_t done = 0;
	for (int k = copiedAt(at); done < size && k < S.copiedCount; k++) {
		const Region* r = &S.r[S.copied[k]];
		size_t off = at + done - S.copiedAt[k];
		size_t n = r->size - off < size - done ? r->size - off : size - done;
		memcpy((uint8_t*)out + done, (const uint8_t*)r->addr + off, n);
		done += n;
	}
	return done;
}

bool snapCopyOut(SnapBuffer* out)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && copiedKind(S.r[i].kind) && !put(out, (const void*)S.r[i].addr, S.r[i].size))
			return false;
	return true;
}

// ---- Applying ----

static bool fail(const char* fmt, const char* a, const char* b, unsigned long long c)
{
	if (!S.error[0])
		snprintf(S.error, sizeof(S.error), fmt, a, b, c);
	S.errors++;
	return false;
}

const char* snapError(void) { return S.error[0] ? S.error : NULL; }

typedef struct {
	const uint8_t* p, *end;
	bool           bad;
} Reader;

static void get(Reader* rd, void* out, size_t n)
{
	if (rd->bad || (size_t)(rd->end - rd->p) < n) {
		rd->bad = true;
		memset(out, 0, n);
		return;
	}
	memcpy(out, rd->p, n);
	rd->p += n;
}

static uint32_t getU32(Reader* rd)
{
	uint32_t v;
	get(rd, &v, 4);
	return v;
}

static void getStr(Reader* rd, char* out, size_t cap)
{
	uint16_t n = 0;
	get(rd, &n, 2);
	if (rd->bad || (size_t)(rd->end - rd->p) < n) {
		rd->bad = true;
		out[0] = 0;
		return;
	}
	size_t k = n < cap - 1 ? n : cap - 1;
	memcpy(out, rd->p, k);
	out[k] = 0;
	rd->p += n;
}

static Region* findStatic(const char* name)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_STATIC && !strcmp(S.r[i].name, name))
			return &S.r[i];
	return NULL;
}

static Region* findAsset(const char* key)
{
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_ASSET && !strcmp(S.r[i].name, key))
			return &S.r[i];
	return NULL;
}

static void* heapAlloc(size_t size)
{
#ifdef __3DS__
	void* p = memalign(32, size ? size : 1); // (as sceneObjectsAlloc: whole cache lines)
	if (p)
		memset(p, 0, size);
	return p;
#else
	return calloc(1, size ? size : 1);
#endif
}

// (a static of pointers: the host's or this copy's, nothing to put back once the heap blocks are gone)
static bool hasPointers(int type) { return type == SNAP_TYPE_PTRS || (type >= 0 && gSnapTypes[type].ptrCount > 0); }

bool snapApplyBegin(const uint8_t* desc, size_t size, SnapLoadAsset loadAsset, void* ctx)
{
	S.error[0] = 0;
	S.errors = 0;
	S.pointersFixed = S.pointersMoved = S.pointersKept = 0;
	// (the statics without pointers as they are, before anything's changed: a join given up puts them back)
	free(S.kept);
	S.keptSize = 0;
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_STATIC && !hasPointers(S.r[i].type))
			S.keptSize += S.r[i].size;
	S.kept = malloc(S.keptSize ? S.keptSize : 1);
	if (!S.kept)
		return fail("out of memory%s%s%llu", "", "", 0);
	for (int i = 0, at = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_STATIC && !hasPointers(S.r[i].type)) {
			memcpy(S.kept + at, (const void*)S.r[i].addr, S.r[i].size);
			at += (int)S.r[i].size;
		}
	free(S.copied);
	free(S.copiedAt);
	S.copied = NULL;
	S.copiedAt = NULL;
	S.copiedCount = 0;
	S.copiedTotal = 0;
	Reader rd = { desc, desc + size, false };
	if (getU32(&rd) != SNAP_MAGIC || getU32(&rd) != SNAP_VERSION)
		return fail("not a snapshot of this version%s%s", "", "", 0);
	if (getU32(&rd) != sizeof(void*))
		return fail("a snapshot from another kind of build%s%s", "", "", 0);
	int n = (int)getU32(&rd);
	// This copy's own heap blocks go: the host's take their place
	S.applying = true;
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].kind == R_HEAP) {
			void* p = (void*)S.r[i].addr;
			bool linear = S.r[i].linear;
#ifndef __3DS__
			memset(p, 0xDD, S.r[i].size); // (the PC test: anything still reading one reads junk, not its old state)
#endif
			snapUntrack(p);
			if (linear && S.linearFree)
				S.linearFree(p);
			else
				free(p);
		}
	for (int i = 0; i < S.count; i++)
		S.r[i].host = 0;
	S.copied = malloc(sizeof(int) * (size_t)(n ? n : 1));
	S.copiedAt = malloc(sizeof(size_t) * (size_t)(n ? n : 1));
	if (!S.copied || !S.copiedAt)
		return fail("out of memory%s%s", "", "", 0);
	for (int k = 0; k < n && !rd.bad; k++) {
		uint8_t kind;
		get(&rd, &kind, 1);
		bool linear = (kind & 0x80) != 0;
		kind &= 0x7F;
		uint32_t bytes = getU32(&rd), count = getU32(&rd);
		uint64_t host;
		get(&rd, &host, 8);
		char type[96], name[200];
		getStr(&rd, type, sizeof(type));
		getStr(&rd, name, sizeof(name));
		if (rd.bad)
			break;
		int t = typeByName(type);
		if (t == -100)
			return fail("the host's type %s isn't in this build's table%s (%llu)", type, "", 0);
		Region* r = NULL;
		if (kind == R_STATIC) {
			r = findStatic(name);
			if (!r || r->size != bytes)
				return fail("the host's %s (%s) isn't registered here or has another size (%llu)", name, type, bytes);
		} else if (kind == R_ASSET) {
			r = findAsset(name);
			if (!r && loadAsset && loadAsset(ctx, name))
				r = findAsset(name);
			if (!r || r->size != bytes)
				return fail("couldn't load %s here, or it has another size (%s%llu)", name, "", bytes);
		} else if (kind == R_HEAP) {
			void* p = linear && S.linearAlloc ? S.linearAlloc(bytes ? bytes : 1) : heapAlloc(bytes);
			if (p && linear && S.linearAlloc)
				memset(p, 0, bytes);
			if (!p)
				return fail("out of memory for a %s block%s (%llu bytes)", type, "", bytes);
			regionTrack(p, bytes, count, t, R_HEAP, NULL, false);
			int h = hashFind((uintptr_t)p);
			r = h >= 0 ? &S.r[S.hash[h] - 1] : NULL;
			if (r)
				r->linear = linear && S.linearAlloc;
			if (!r)
				return fail("couldn't register a %s block%s%llu", type, "", 0);
		} else
			return fail("a region of an unknown kind%s%s (%llu)", "", "", kind);
		r->host = (uintptr_t)host;
		if (copiedKind(kind)) {
			S.copied[S.copiedCount] = (int)(r - S.r);
			S.copiedAt[S.copiedCount++] = S.copiedTotal;
			S.copiedTotal += bytes;
		}
	}
	if (rd.bad)
		return fail("the snapshot's description is cut short%s%s%llu", "", "", 0);
	return true;
}

bool snapApplyBytes(size_t at, const uint8_t* bytes, size_t size)
{
	if (at + size > S.copiedTotal)
		return fail("bytes past the snapshot's end%s%s (%llu)", "", "", (unsigned long long)at);
	// (the region holding `at`, then on through the ones after it)
	int lo = copiedAt(at);
	while (size > 0 && lo < S.copiedCount) {
		Region* r = &S.r[S.copied[lo]];
		size_t off = at - S.copiedAt[lo];
		size_t n = r->size - off < size ? r->size - off : size;
		memcpy((uint8_t*)r->addr + off, bytes, n);
		bytes += n;
		at += n;
		size -= n;
		lo++;
	}
	return true;
}

// (the regions by the host's address, for turning the host's pointers into this copy's)
typedef struct {
	uintptr_t host, addr;
	uint32_t  size;
} Map;

static Map* gMap;
static int  gMapCount;

static int mapCompare(const void* a, const void* b)
{
	uintptr_t x = ((const Map*)a)->host, y = ((const Map*)b)->host;
	return x < y ? -1 : x > y;
}

static const Map* mapFind(uintptr_t v)
{
	int lo = 0, hi = gMapCount - 1, best = -1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (gMap[mid].host <= v) {
			best = mid;
			lo = mid + 1;
		} else
			hi = mid - 1;
	}
	if (best < 0)
		return NULL;
	const Map* m = &gMap[best];
	return v - m->host <= m->size ? m : NULL; // (one past the end too: an end pointer)
}

static void fixPointer(uint8_t* slot, bool maybe, const Region* in, size_t at)
{
	uintptr_t v;
	memcpy(&v, slot, sizeof(v));
	if (!v)
		return;
	const Map* m = mapFind(v);
	if (m) {
		uintptr_t w = m->addr + (v - m->host);
		memcpy(slot, &w, sizeof(w));
		S.pointersFixed++;
		S.pointersMoved += w != v;
		return;
	}
	if (maybe || (v >= S.imageLo && v < S.imageHi)) {
		S.pointersKept++;
		return;
	}
	char where[160];
	snprintf(where, sizeof(where), "%s %s+%u", in->name ? in->name : "a block of", typeName(in->type), (unsigned)at);
	fail("a pointer in %s points into nothing the snapshot knows%s (%llx)", where, "", (unsigned long long)v);
}

static void fixType(int type, uint8_t* base, bool maybe, const Region* in, size_t at)
{
	if (type == SNAP_TYPE_PTRS) {
		fixPointer(base, maybe, in, at);
		return;
	}
	if (type < 0)
		return;
	const SnapType* t = &gSnapTypes[type];
	for (uint32_t e = 0; e < t->ptrCount; e++) {
		const SnapPtr* p = &t->ptrs[e];
		for (uint32_t i = 0; i < p->count; i++) {
			size_t off = p->offset + (size_t)i * p->stride;
			if (p->sub < 0)
				fixPointer(base + off, maybe || p->kind == SNAP_MAYBE, in, at + off);
			else
				fixType(p->sub, base + off, maybe || p->kind == SNAP_MAYBE, in, at + off);
		}
	}
}

bool snapApplyEnd(void)
{
	free(gMap);
	gMapCount = 0;
	gMap = malloc(sizeof(Map) * (size_t)(S.count ? S.count : 1));
	if (!gMap)
		return fail("out of memory%s%s%llu", "", "", 0);
	for (int i = 0; i < S.count; i++)
		if (S.r[i].live && S.r[i].host)
			gMap[gMapCount++] = (Map){ S.r[i].host, S.r[i].addr, S.r[i].size };
	qsort(gMap, (size_t)gMapCount, sizeof(Map), mapCompare);
	for (int i = 1; i < gMapCount; i++)
		if (gMap[i].host < gMap[i - 1].host + gMap[i - 1].size)
			return fail("two of the host's regions overlap%s%s (at %llx)", "", "", (unsigned long long)gMap[i].host);
	for (int k = 0; k < S.copiedCount && S.errors < 50; k++) {
		const Region* r = &S.r[S.copied[k]];
		size_t elem = r->count ? r->size / r->count : r->size;
		for (uint32_t i = 0; i < r->count; i++)
			fixType(r->type, (uint8_t*)r->addr + (size_t)i * elem, false, r, (size_t)i * elem);
	}
	free(gMap);
	gMap = NULL;
	gMapCount = 0;
	if (S.errors)
		return false;
	S.applying = false;
	free(S.kept);
	S.kept = NULL;
	S.keptSize = 0;
	return true;
}

void snapApplyAbort(void)
{
	if (S.applying) {
		// (the host's blocks made so far)
		for (int i = 0; i < S.count; i++)
			if (S.r[i].live && S.r[i].kind == R_HEAP && S.r[i].host) {
				void* p = (void*)S.r[i].addr;
				bool linear = S.r[i].linear;
				snapUntrack(p);
				if (linear && S.linearFree)
					S.linearFree(p);
				else
					free(p);
			}
		// (the statics: of pointers, nothing; the others as they were)
		for (int i = 0, at = 0; i < S.count; i++) {
			Region* r = &S.r[i];
			if (!r->live || r->kind != R_STATIC)
				continue;
			if (hasPointers(r->type)) {
				memset((void*)r->addr, 0, r->size);
			} else {
				if (S.kept && (size_t)at + r->size <= S.keptSize)
					memcpy((void*)r->addr, S.kept + at, r->size);
				at += (int)r->size;
			}
		}
		for (int i = 0; i < S.count; i++)
			S.r[i].host = 0;
	}
	S.applying = false;
	free(S.kept);
	S.kept = NULL;
	S.keptSize = 0;
	free(S.copied);
	free(S.copiedAt);
	S.copied = NULL;
	S.copiedAt = NULL;
	S.copiedCount = 0;
	S.copiedTotal = 0;
	free(gMap);
	gMap = NULL;
	gMapCount = 0;
}

// ---- Files (the PC test) ----

static bool writeBlock(FILE* f, const void* p, uint64_t n) { return fwrite(&n, 8, 1, f) == 1 && (!n || fwrite(p, 1, (size_t)n, f) == n); }

bool snapWriteFile(const char* path, const void* extra, size_t extraSize)
{
	SnapBuffer d = { 0 }, b = { 0 };
	bool ok = snapDescribe(&d) && snapCopyOut(&b);
	FILE* f = ok ? fopen(path, "wb") : NULL;
	ok = f && writeBlock(f, d.data, d.size) && writeBlock(f, b.data, b.size) && writeBlock(f, extra, extraSize);
	if (f)
		ok = fclose(f) == 0 && ok;
	snapBufferFree(&d);
	snapBufferFree(&b);
	return ok;
}

static void* readBlock(FILE* f, size_t* n)
{
	uint64_t size;
	if (fread(&size, 8, 1, f) != 1)
		return NULL;
	void* p = malloc(size ? (size_t)size : 1);
	if (p && size && fread(p, 1, (size_t)size, f) != size) {
		free(p);
		return NULL;
	}
	*n = (size_t)size;
	return p;
}

bool snapReadFile(const char* path, SnapLoadAsset loadAsset, void* ctx, void** extra, size_t* extraSize)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return fail("can't open %s%s%llu", path, "", 0);
	size_t dn = 0, bn = 0, en = 0;
	uint8_t* d = readBlock(f, &dn);
	uint8_t* b = d ? readBlock(f, &bn) : NULL;
	void* e = b ? readBlock(f, &en) : NULL;
	fclose(f);
	bool ok = d && b && e && snapApplyBegin(d, dn, loadAsset, ctx) && snapApplyBytes(0, b, bn) && snapApplyEnd();
	free(d);
	free(b);
	if (ok && extra) {
		*extra = e;
		*extraSize = en;
	} else
		free(e);
	if (!ok && !S.error[0])
		fail("%s is cut short%s%llu", path, "", 0);
	return ok;
}

bool snapPeekExtra(const char* path, void** extra, size_t* extraSize)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	size_t dn = 0, bn = 0;
	void* d = readBlock(f, &dn);
	void* b = d ? readBlock(f, &bn) : NULL;
	void* e = b ? readBlock(f, extraSize) : NULL;
	fclose(f);
	free(d);
	free(b);
	*extra = e;
	return e != NULL;
}

SnapStats snapStats(void)
{
	SnapStats st = { 0 };
	for (int i = 0; i < S.count; i++) {
		const Region* r = &S.r[i];
		if (!r->live)
			continue;
		if (r->kind == R_STATIC) {
			st.statics++;
			st.staticBytes += r->size;
		} else if (r->kind == R_HEAP) {
			st.heap++;
			st.heapBytes += r->size;
		} else {
			st.assets++;
			st.assetBytes += r->size;
		}
	}
	st.pointersFixed = S.pointersFixed;
	st.pointersMoved = S.pointersMoved;
	st.pointersKept = S.pointersKept;
	return st;
}
