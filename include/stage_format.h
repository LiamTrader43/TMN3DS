// On-disk layout of TMN3DS stages (.stg), produced by tools/pack_stages.py.
// All values are little-endian. Sections follow the header in the order listed in TstgHeader.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "anim_format.h"

#define TSTG_MAGIC   0x47545354u /* "TSTG" */
#define TSTG_VERSION 5

enum {
	TSTG_FLIP_H      = 1 << 0,
	TSTG_FLIP_V      = 1 << 1,
	TSTG_TRANSLUCENT = 1 << 2,
	TSTG_START_OFF   = 1 << 3, // object starts inactive / invisible
	TSTG_RANDOM_FRAME = 1 << 4, // anims: start on a random frame instead of initialFrame
};

typedef struct {
	uint32_t magic;
	uint16_t version;
	uint16_t sheetCount;     // u32 string offsets: .t3x paths relative to the data root; then (paletteGroups) the
	                         // palettes, 256 RGBA8 each (as drawn, index 0 clear), and each sheet's (u8, TANM_DIRECT:
	                         // a direct color sheet; else its palette's: a sheet of L8 or L4 palette indices), padded
	                         // to 4 bytes
	uint16_t priorityCount;  // TstgPriority[]: draw layers, back to front
	uint16_t animSetCount;   // u32 string offsets: .anm paths relative to the data root
	uint32_t imageCount;     // TstgImage[]
	uint32_t pieceCount;     // TanmPiece[], offsets relative to the image's top-left
	uint32_t spriteCount;    // TstgSprite[]
	uint32_t animCount;      // TstgAnim[]
	uint32_t objectCount;    // TstgObject[]
	uint32_t stringBytes;
	uint16_t playfieldW, playfieldH;
	uint8_t  bgColor[4];
	uint32_t music;          // string offsets
	uint32_t musicIntro;
	uint16_t hmWidth;        // heightmap, after the object table, hmWidth * hmHeight cells (row-major) in each of:
	uint16_t hmHeight;       //   int16 heights, uint16 flags, int16 pit detection heights,
	                         //   uint16 collision tile flags, uint16 collision tile flags with tile flip applied,
	                         //   uint8 collision tile ids (Tile.TileID: its speed modifier)
	                         // each as its distinct strips of 32 cells: u32 strip count (0: the stage has none of it),
	                         // then u16 per strip of the array (cell i in its i >> 5th) its place among them, then the
	                         // strips; each part padded to 4 bytes (physics.c physicsReadMap)
	uint16_t hmTileSize;
	uint16_t pathCount;      // camera path: float x, y pairs (camera center), after the heightmap
	uint16_t paletteGroups;  // the sheets' palettes (0: every sheet is direct color)
	uint16_t reserved;
} TstgHeader;

// The sheet table, palettes and sheets' palettes after the header
static inline size_t tstgSheetTables(const TstgHeader* h)
{
	return h->sheetCount * 4u + (h->paletteGroups ? h->paletteGroups * 1024u + ((h->sheetCount + 3u) & ~3u) : 0);
}

// Heightmap flags (the game's PlayfieldFlag values).
enum {
	TSTG_HM_WALL          = 0x0080,
	TSTG_HM_FLOOR         = 0x0100,
	TSTG_HM_PIT           = 0x0200,
	TSTG_HM_DIAGONAL_TLBR = 0x1000,
	TSTG_HM_DIAGONAL_TRBL = 0x2000,
};
#define TSTG_HM_PIT_HEIGHT (-128)
#define TSTG_HM_WALL_HEIGHT 32767

typedef struct {
	uint32_t name;
	uint8_t  background;     // background layers don't sort by Y
	uint8_t  reserved[3];
} TstgPriority;

typedef struct {
	uint32_t pieceFirst;
	uint16_t pieceCount;
	uint16_t reserved;
	uint16_t w, h;           // full (untrimmed) size, needed to mirror flipped images
} TstgImage;

// A static image (the game's TextureGameObject). Drawn with its top-left at pos - origin, offset by
// parallax: (pos + origin - cameraCenter) * parallax.
typedef struct {
	uint32_t image;
	float    x, y, z;
	float    originX, originY;
	float    parallaxX, parallaxY;
	uint8_t  priority;
	uint8_t  flags;          // TSTG_*
	uint16_t reserved;
	uint8_t  color[4];
} TstgSprite;

// A looping decorative animation (the game's BasicAnimatedGameObject and relatives).
typedef struct {
	uint16_t set;            // index into the anim set table
	uint16_t initialFrame;
	uint32_t anim;           // string offset: animation name
	float    x, y, z;
	float    parallaxX, parallaxY;
	uint8_t  priority;
	uint8_t  flags;          // TSTG_*
	uint8_t  palette;
	uint8_t  variant;        // its texture variant (CurrentPalette naming one of a multi-texture set's: 0 otherwise)
	uint8_t  color[4];
} TstgAnim;

// Any other scene object (enemies, triggers, pickups...), kept for gameplay and debugging.
// One object is added by the packer rather than taken from the scene: "IntroPlayerStart" (named after the
// cutscene), where the stage's intro cutscene leaves the first player. Most stages start that way rather
// than at their PlayerSpawnPoint.
typedef struct {
	uint32_t type;           // string offsets
	uint32_t name;
	float    x, y, z;
	uint8_t  priority;
	uint8_t  flags;
	uint16_t reserved;
} TstgObject;

_Static_assert(sizeof(TstgHeader) == 64, "TstgHeader layout");
_Static_assert(sizeof(TstgPriority) == 8, "TstgPriority layout");
_Static_assert(sizeof(TstgImage) == 12, "TstgImage layout");
_Static_assert(sizeof(TstgSprite) == 40, "TstgSprite layout");
_Static_assert(sizeof(TstgAnim) == 36, "TstgAnim layout");
_Static_assert(sizeof(TstgObject) == 24, "TstgObject layout");
