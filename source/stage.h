// Loading and drawing of packed stages (.stg, see include/stage_format.h).
#pragma once
#include "anim.h"
#include "physics.h"
#include "stage_format.h"

typedef struct {
	void*               blob;
	const TstgHeader*   hdr;
	const uint32_t*     sheetNames;
	const TstgPriority* priorities;
	const uint32_t*     animSetNames;
	const TstgImage*    images;
	const TanmPiece*    pieces;
	const TstgSprite*   sprites;
	const TstgAnim*     anims;
	const TstgObject*   objects;
	const int16_t*      heights;      // heightmap, hmWidth * hmHeight
	const uint16_t*     hmFlags;
	const int16_t*      pitHeights;
	const uint16_t*     tileMasks;        // collision tile flags
	const uint16_t*     tileMasksFlipped; // ...with the tile's horizontal flip applied
	const uint8_t*      tileIds;          // the collision tiles' ids (NULL: a version 3 stage, none)
	const float*        path;         // camera path, pathCount (x, y) pairs
	const char*         strings;
	C3D_Tex*            sheets;
	AnimSet*            animSets;     // loaded lazily, the first time one of their anims is on screen
	bool*               animSetTried; // load attempted (failed loads aren't retried)
	Animator*           animators;    // one per TstgAnim
	bool*               animLive;     // one per TstgAnim: a scene object (BasicAnim) draws it instead
	uint8_t             backgroundColor[4]; // the color overlays' colors: behind (on BackgroundFlash)
	uint8_t             foregroundColor[4]; // ...and over everything (on AboveForegroundVFX)
} Stage;

// Lists the .stg files on the SD card (paths relative to the data root), sorted. Scans once.
int         stageFindAll(char* const** paths);
bool        stageLoad(Stage* st, const char* path);
// A stage in two parts (a stage of several rooms keeps every room's data, but only the current room's graphics):
// its data (layout, collision, camera path), then its sheets; stageFreeGraphics lets go of the sheets and animation
// sets, keeping the data. stageLoad does both.
bool        stageLoadData(Stage* st, const char* path);
bool        stageLoadGraphics(Stage* st);
void        stageFreeGraphics(Stage* st);
void        stageFree(Stage* st);
const char* stageString(const Stage* st, uint32_t offset);
int         stageLoadedAnimSets(const Stage* st);

// The stage's collision data, for physics.c.
CollisionMap stageCollisionMap(const Stage* st);
// Heightmap cell lookup (for debug drawing; use physics.h for collision); out-of-range cells return false.
bool     stageCell(const Stage* st, int tx, int ty, int16_t* height, uint16_t* flags);
// Finds the first object of a type; returns NULL if none.
const TstgObject* stageFindObject(const Stage* st, const char* type);

// Something drawn in the stage's draw order (players, enemies...), on the Default layer by its Y.
typedef struct {
	const AnimSet* set;
	uint32_t       frame;
	float          x, y, z;       // ground position and height; drawn at (x, y - z)
	bool           flipX;
	const AnimSet* underlaySet;   // drawn just beneath the actor (Mondo's skateboard), or NULL
	uint32_t       underlayFrame;
	bool           underlayOver;  // (drawn just over it instead)
	const AnimSet* overlaySet;    // drawn just over the actor (an enemy's weapon), or NULL
	uint32_t       overlayFrame;
	bool           overlayBehind; // (EquipmentRenderInFront false: drawn just beneath it instead)
	const AnimSet* vfxSet;        // drawn over everything of the actor, untinted (a player's VFX layer), or NULL
	uint32_t       vfxFrame;
	float          alpha;         // opacity (Animator.AnimColor's alpha); 0 means opaque
	int            ghostCount;    // motion-trail afterimages behind it, each one flat color (screen positions)
	struct { uint32_t frame; float x, y; bool flipX; u32 color; } ghosts[3];
	bool           hidden;        // only its shadow is drawn
	bool           flipY;
	float          scale;         // Animator.Scale around its origin (the screen toss); 0 means 1
	float          rotation;      // radians, around its origin (particles)
	const char*    layer;         // its render priority's name; NULL or "" for the Default layer
	bool           inPit;         // inside a pit (GameObject2d.GetGamePriorityInfo): on the stage's PitObjects layer
	                              // when that's behind its own (and its own isn't a background one)
	bool           tinted;        // a color laid over the sprite and its overlay: lerp(sprite, tint, tintBlend)
	u32            tint;
	float          tintBlend;
	bool           flashMode;     // the tint is the game's Flash mode (lerp toward min(lightness + tint, 1)), not a plain lerp
	bool           shadow;        // the game's silhouette shadow on the ground at floorHeight
	float          floorHeight;
	const AnimSet* boardSet;      // its board (riding, RenderFlat): drawn flat with the shadows, at boardX/boardY, or NULL
	uint32_t       boardFrame;
	float          boardX, boardY;
	bool           boardFlipX;
	bool           clipped;       // only its part within [clipL, clipR) x [clipT, clipB) (world screen space), unflipped
	float          clipL, clipT, clipR, clipB;
} StageActor;

void stageLoadAnimSets(Stage* st);
// Where the stage's animated pieces' sets can come from instead of the stage's own copies (packed with only the
// animations its pieces play): borrow(path, palette row, out) fills *out with a view of the same set that someone else
// holds (and frees) and returns true, or returns false (then the stage loads its own). NULL: always its own.
void stageSetAnimSetLender(bool (*borrow)(const char* path, int palette, AnimSet* out));
void stageUpdate(Stage* st, float dt);
// Draws everything visible with the 400x240 view's top-left at (viewX, viewY). Parallax layers move
// relative to (centerX, centerY), the center of the game camera's 480x270 frame.
void stageDraw(Stage* st, float viewX, float viewY, float centerX, float centerY, const StageActor* actors,
               int actorCount);
// The port's stereoscopic 3D: the eye stageDraw draws for, its side times the 3D slider (-1 to 1: the left eye's
// negative), each layer moved by its depth; 0: the plain picture.
void stageSetStereo(float eye);
// Whether it's built in (make STEREO3D=1; off by default)
#ifdef STEREO_3D
#define STEREO_3D_ON 1
#else
#define STEREO_3D_ON 0
#endif
