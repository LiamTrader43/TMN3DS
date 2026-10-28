// On-disk layout of TMN3DS animation sets (.anm), produced by tools/pack_anims.py.
// All values are little-endian. Sections follow the header in the order listed in TanmHeader.
#pragma once
#include <stdint.h>

#define TANM_MAGIC   0x4D4E4154u /* "TANM" */
#define TANM_VERSION 3
#define TANM_NONE    0xFFFFFFFFu

enum {
	TANM_ANIM_CYCLE_ON_LAST_FRAME = 1 << 0,
	TANM_ANIM_FREEZE_ON_ALLOWED   = 1 << 1,
	TANM_ANIM_APART               = 1 << 2, // on sheets of its own, left out of a whole-set preload (pack_anims.py)
};

enum {
	TANM_FRAME_FREEZABLE = 1 << 0,
};

enum {
	TANM_MSG_EVENT = 0, // data is an event string such as "EndOfAntic" or "SpawnFX:..."
	TANM_MSG_SOUND = 1, // data is a sound id
};

#define TANM_DIRECT 0xFF // (a sheet's palette group: none, it's a direct color sheet)

typedef struct {
	uint32_t magic;
	uint16_t version;
	uint16_t sheetCount;    // u32 string offsets: .t3x paths relative to romfs:/
	uint16_t paletteRows;   // the game's palette rows (a character's colors: the row it's drawn in picks), or 0
	uint16_t paletteGroups; // 0: sheets are direct color. Otherwise sheets are palette indices (L8 or L4, index 0
	                        // clear) and max(paletteRows, 1) * paletteGroups * 256 RGBA8 colors (as drawn) follow the
	                        // sheet table, then each sheet's group (u8, TANM_DIRECT: a direct color sheet), padded to 4
	                        // bytes: a sheet is drawn through its group's palette in the row drawn (without rows, the
	                        // set's own colors: the same in every row)
	uint16_t variantCount;  // texture variants (alternate texture sets selected at runtime)
	uint16_t animCount;     // TanmAnim[]
	uint32_t frameCount;    // TanmFrame[]
	uint32_t pieceCount;    // TanmPiece[]
	uint32_t boxCount;      // TanmBox[]
	uint32_t anchorCount;   // TanmAnchor[]
	uint32_t msgCount;      // TanmMsg[]
	uint32_t stringBytes;   // NUL-terminated string blob; offsets index into it
	// After the sheet table (and palettes, if any) comes TanmFrameImage[variantCount * frameCount], indexed [variant * frameCount + frame].
} TanmHeader;

typedef struct {
	uint32_t name;          // string offset
	uint32_t firstFrame;
	uint16_t frameCount;
	uint16_t flags;         // TANM_ANIM_*
} TanmAnim;

typedef struct {
	float    duration;      // seconds
	uint32_t boxFirst;      // attackCount attack boxes, then vulnCount vulnerability boxes
	uint32_t anchorFirst;
	uint32_t msgFirst;
	uint8_t  attackCount;
	uint8_t  vulnCount;
	uint8_t  anchorCount;
	uint8_t  msgCount;
	uint16_t flags;         // TANM_FRAME_*
	// The frame's rectangle as the game defines it (before packing trims it): offset from the origin
	// (the game truncates the float offset) and size. Used for on-screen visibility.
	int16_t  rectX, rectY, rectW, rectH;
	uint16_t reserved;
} TanmFrame;

typedef struct {
	uint32_t pieceFirst;    // TANM_NONE when the frame draws nothing
	uint16_t pieceCount;
	uint16_t reserved;
} TanmFrameImage;

// A rectangle of a sheet drawn at (offX, offY) relative to the object's origin, unflipped.
// When flipped horizontally the piece is mirrored and drawn at x = -(offX + w).
typedef struct {
	uint16_t sheet;
	uint16_t x, y, w, h;
	int16_t  offX, offY;
	uint16_t reserved;
} TanmPiece;

typedef struct {
	uint32_t name;
	int16_t  x, y, w, h;    // relative to the object's origin, unflipped
} TanmBox;

typedef struct {
	uint32_t name;
	float    x, y;
} TanmAnchor;

typedef struct {
	uint32_t kind;          // TANM_MSG_*
	uint32_t data;          // string offset
} TanmMsg;

_Static_assert(sizeof(TanmHeader) == 40, "TanmHeader layout");
_Static_assert(sizeof(TanmAnim) == 12, "TanmAnim layout");
_Static_assert(sizeof(TanmFrame) == 32, "TanmFrame layout");
_Static_assert(sizeof(TanmFrameImage) == 8, "TanmFrameImage layout");
_Static_assert(sizeof(TanmPiece) == 16, "TanmPiece layout");
_Static_assert(sizeof(TanmBox) == 12, "TanmBox layout");
_Static_assert(sizeof(TanmAnchor) == 12, "TanmAnchor layout");
_Static_assert(sizeof(TanmMsg) == 8, "TanmMsg layout");
