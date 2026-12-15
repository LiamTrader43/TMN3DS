// The running game's state, copied to a 3DS joining a co-op game in progress (and, in the PC scene test, written to
// a file and read back in another process).
//
// Everything the game's next frames depend on is registered here as a region:
//   - statics (SNAP_STATIC): the same address in every copy of the same build, copied in place;
//   - heap blocks (SNAP_CALLOC/SNAP_TRACK ... SNAP_FREE): copied into blocks of their own on the joining 3DS. Only blocks
//     the copied state owns: the joining 3DS frees its own registered blocks for the host's, so one kept by something
//     the snapshot doesn't copy would be freed under it;
//   - loaded data (SNAP_ASSET, by key: the file it came from): not copied, the joining 3DS has its own.
// Each copied region has a type (its element type and count). The type table (snaptypes_*.inc, generated from a
// build's debug information by tools/snapshot/gen_snaptypes.py) says where each type holds pointers: once the joining
// 3DS has every region's bytes, it turns each of the host's pointers into its own (the same place in its own copy of
// the region pointed into). A pointer into nothing it knows stops the copy with its type and place: a region left
// unregistered is found the first time it matters, not by a desync later.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A run of pointers (sub < 0), or of structs holding pointers (sub: the struct's gSnapTypes index), in a type
typedef struct {
	uint32_t offset, count, stride;
	int16_t  sub;
	uint8_t  kind; // SNAP_PTR: a pointer; SNAP_MAYBE: a union's (translated only when it points into a region)
} SnapPtr;

enum { SNAP_PTR = 1, SNAP_MAYBE = 2 };

typedef struct {
	const char*    name;
	uint32_t       size;
	const SnapPtr* ptrs;
	uint32_t       ptrCount;
} SnapType;

extern const SnapType gSnapTypes[];
extern const int      gSnapTypeCount;

// Built-in types: plain data, and an array of pointers
#define SNAP_TYPE_RAW  (-1)
#define SNAP_TYPE_PTRS (-2)

// ---- Registration ----

// (names a type for the type table: one used only through snapTypeIndex)
#define SNAP_TYPE(T)
// A static (an array of T, or one)
#define SNAP_STATIC(var, T) snapStatic(#var, &(var), sizeof(var), sizeof(T), #T)
// A heap block of n T, cleared, registered; freed with SNAP_FREE
#define SNAP_CALLOC(n, T) ((T*)snapCalloc((size_t)(n), sizeof(T), #T))
// A block allocated elsewhere (aligned, say), registered as n T
#define SNAP_TRACK(p, n, T) snapTrack((p), (size_t)(n), sizeof(T), #T)
// A block in the other heap (the 3DS's linear heap: snapSetLinear's), registered as n T; untracked before it's freed
#define SNAP_TRACK_LINEAR(p, n, T) snapTrackLinear((p), (size_t)(n), sizeof(T), #T)
// realloc of a registered block (or NULL) to n T
#define SNAP_REALLOC(p, n, T) ((T*)snapRealloc((p), (size_t)(n), sizeof(T), #T))
#define SNAP_FREE(p) snapFree(p)
#define SNAP_UNTRACK(p) snapUntrack(p)
// Loaded data, the same on every 3DS: pointers into it become pointers into the joining 3DS's copy of the same key
#define SNAP_ASSET(key, p, size) snapAsset((key), (p), (size))

void  snapStatic(const char* name, void* p, size_t size, size_t elemSize, const char* type);
void  snapStaticForget(void* p); // (a static the snapshot no longer copies: a mode's own, as it ends)
void  snapTrackLinear(void* p, size_t count, size_t elemSize, const char* type);
// The linear heap's allocator (a joining 3DS makes the host's linear blocks there; NULL: the regular heap)
void  snapSetLinear(void* (*alloc)(size_t size), void (*release)(void* p));
void* snapCalloc(size_t count, size_t elemSize, const char* type);
void  snapTrack(void* p, size_t count, size_t elemSize, const char* type);
void* snapRealloc(void* p, size_t count, size_t elemSize, const char* type);
void  snapFree(void* p);
void  snapUntrack(void* p);
void  snapAsset(const char* key, const void* p, size_t size);
void  snapAssetForget(const void* p);
// The statics are registered once; the heap blocks and loaded data come and go with the stage
void  snapForgetHeap(void);
// (a tag for the regions registered from now on, 0 at first; the heap blocks registered with one forgotten: a test
// host's that doesn't free what it's done with)
uint8_t snapSetTag(uint8_t tag); // (the one before)
void  snapForgetTagged(uint8_t tag);
// Where the build's own code and data are (pointers there are the same on every copy of the build)
void  snapSetImage(uintptr_t lo, uintptr_t hi);
// Registration problems (a size that doesn't match the type table, the table full): the first, or NULL
const char* snapRegistrationError(void);

// ---- Copying ----

// The host's description of its state (the regions: kind, type, count, the host's address, a name), then each copied
// region's bytes in order. The joining 3DS reads the description, makes its regions, takes the bytes, then fixes the
// pointers.
typedef struct {
	uint8_t* data;
	size_t   size, cap;
} SnapBuffer;

void   snapBufferFree(SnapBuffer* b);
// The description of everything registered (heap blocks, statics, loaded data)
bool   snapDescribe(SnapBuffer* out);
// The bytes copied, in the description's order (all of them: a file; a transfer can send them in pieces)
size_t snapCopiedSize(void);
bool   snapCopyOut(SnapBuffer* out);
// Some of them from where they are (after snapDescribe, nothing changed since: the host waits while it sends)
size_t snapCopiedRead(size_t at, void* out, size_t size);

// The joining side. loadAsset(ctx, key) makes sure that data is loaded (registering it) and says whether it could.
typedef bool (*SnapLoadAsset)(void* ctx, const char* key);
// Begins: frees this copy's own heap blocks, makes one for each of the host's, loads missing data
bool   snapApplyBegin(const uint8_t* desc, size_t size, SnapLoadAsset loadAsset, void* ctx);
// The copied bytes, from `at` in snapCopyOut's order
bool   snapApplyBytes(size_t at, const uint8_t* bytes, size_t size);
// Ends: every pointer turned into this copy's own
bool   snapApplyEnd(void);
// Given up after snapApplyBegin (the transfer failed, or the end did): the host's blocks freed, the statics of
// pointers zeroed, the others back as they were. This copy's own heap blocks are gone already: the state's an empty
// one, safe to free as a stage that had nothing in it (its loaded data the caller's to free: a static's that owned it).
void   snapApplyAbort(void);
const char* snapError(void);

// (the PC test) the whole state to a file and back
bool snapWriteFile(const char* path, const void* extra, size_t extraSize);
bool snapReadFile(const char* path, SnapLoadAsset loadAsset, void* ctx, void** extra, size_t* extraSize);
// (only its extra block: what the reading run needs before it loads, malloc'd)
bool snapPeekExtra(const char* path, void** extra, size_t* extraSize);

// Counts for logs and tests
typedef struct {
	int    statics, heap, assets;
	size_t staticBytes, heapBytes, assetBytes;
	int    pointersFixed, pointersMoved, pointersKept; // (moved: to another address than the host's)
} SnapStats;
SnapStats snapStats(void);
