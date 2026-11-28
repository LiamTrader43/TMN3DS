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
	CollisionMap        map;          // the heightmap (its arrays in the blob)
	const float*        path;         // camera path, pathCount (x, y) pairs
	const char*         strings;
	C3D_Tex*            sheets;
	const uint8_t*      palettes;     // the sheets' palettes, 256 RGBA8 each (NULL: none)
	const uint8_t*      sheetGroups;  // each sheet's palette (TANM_DIRECT: a direct color sheet)
	AnimSet*            animSets;     // loaded lazily, the first time one of their anims is on screen
	bool*               animSetTried; // load attempted (failed loads aren't retried)
	Animator*           animators;    // one per TstgAnim
	bool*               animLive;     // one per TstgAnim: a scene object (BasicAnim) draws it instead
	bool*               spriteOff;    // one per TstgSprite: not drawn (survival: another background's)
	const float**       spriteAlpha;  // one per TstgSprite: its object's color alpha (a triggered fade), or NULL
	const float**       animAlpha;    // one per TstgAnim: the same, for an anim the stage itself draws
	uint8_t             backgroundColor[4]; // the color overlays' colors: behind (on BackgroundFlash)
	uint8_t             foregroundColor[4]; // ...and over everything (on AboveForegroundVFX)
	// (the layers stageDraw puts things on, found by name at load: -1 when the stage hasn't one)
	int                 dimLayer, foregroundLayer, actorLayer, shadowLayer, pitLayer;
	// A scene that isn't 3D (the world map; set by its caller after stageLoad): its render priorities have no Y, so
	// everything on a layer is at one depth and the engine's list order decides (GameObjectLayer.Render: the scene's
	// objects in order, the later over the earlier). Each layer: the actors marked beforeStageAnims, then the stage's
	// sprites and anims, then the other actors, each in its own order; never by Y.
	bool                listOrder;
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
	uint8_t        variant;       // the set's texture variant its frame's drawn from (a decoration's CurrentPalette)
	float          x, y, z;       // ground position and height; drawn at (x, y - z)
	bool           flipX;
	// An ExpandableHazard's row as one actor: copies repeatFrom to repeatFrom + repeat - 1 of it, copy k at repeatX +
	// k * repeatSpacing (copy 0 at repeatX itself; x is the first's), drawn one after another in its place, each left
	// out that its own actor would have been (stage.c rowCopyX). Only for an actor drawn plainly (none of the parts and
	// effects below: game.c actorPlain). 0 or 1: the actor alone.
	uint16_t       repeat, repeatFrom;
	int            repeatSpacing;
	float          repeatX;
	const AnimSet* underlaySet;   // drawn just beneath the actor (Mondo's skateboard), or NULL
	uint32_t       underlayFrame;
	bool           underlayOver;  // (drawn just over it instead)
	const AnimSet* overlaySet;    // drawn just over the actor (an enemy's weapon), or NULL
	uint32_t       overlayFrame;
	bool           overlayBehind; // (EquipmentRenderInFront false: drawn just beneath it instead)
	const AnimSet* charOverlaySet; // Character._overlayAnimator (its own set, playing): drawn just in front of it (a draw
	uint32_t       charOverlayFrame; // of its own, its render priority 1e-5 before the actor's), or NULL
	float          charOverlayDX, charOverlayDY; // (its OverlayAnimationOffset: x, y - z)
	const AnimSet* rankSet;       // drawn right over its frame, in its tint (an enemy's rank overlay, Enemy.RenderCustomOverlay)
	uint32_t       rankFrame;
	const AnimSet* vfxSet;        // drawn over everything of the actor, untinted (a player's VFX layer), or NULL
	uint32_t       vfxFrame;
	bool           vfxBehind;     // (drawn just beneath it instead: a burnt player's flames)
	bool           vfxTinted;     // (in the actor's flash: the infinite ninja power flash, Player.Render's)
	float          alpha;         // opacity (Animator.AnimColor's alpha); 0 means opaque
	bool           colorFade;     // that alpha drawn as Renderer.DrawTexture draws its color's (a BasicAnim's fades)
	int            ghostCount;    // motion-trail afterimages behind it, each one flat color (screen positions)
	struct { uint32_t frame; float x, y; bool flipX; u32 color; } ghosts[3];
	bool           hidden;        // only its shadow is drawn
	bool           flipY;
	float          scale;         // Animator.Scale around its origin (the screen toss); 0 means 1
	float          rotation;      // radians, around its origin (particles)
	const char*    layer;         // its render priority's name; NULL or "" for the Default layer
	bool           inPit;         // inside a pit (GameObject2d.GetGamePriorityInfo): on the stage's PitObjects layer
	                              // when that's behind its own (and its own isn't a background one)
	u32            multiply;      // drawn multiplied by this color, its alpha too (Render's color argument), or 0
	bool           tinted;        // a color laid over the sprite and its overlay: lerp(sprite, tint, tintBlend)
	u32            tint;
	float          tintBlend;
	bool           flashMode;     // the tint is the game's Flash mode (lerp toward min(lightness + tint, 1)), not a plain lerp
	bool           trailMode;     // the game's Trail tint mode in trailColor (anim.c animBeginTrail): untinted
	uint8_t        trailColor[4];
	bool           outline;       // OutlineShader (4-way): a 1-pixel outline just outside its frame's pixels, outlineColor
	u32            outlineColor;
	int            outlineGhostCount; // outline-only afterimages (OutlineMotionTrailFilter), before (under) it
	struct { uint32_t frame; float x, y; bool flipX; u32 color; } outlineGhosts[3];
	bool           shadow;        // the game's silhouette shadow on the ground at floorHeight
	const AnimSet* shadowEquipSet; // its equipment's silhouette with it (_shadowEquipment: its weapon), or NULL
	uint32_t       shadowEquipFrame;
	const AnimSet* shadowVehicleSet; // its board's silhouette at its shadow's place (RenderShadowLayers' vehicle pass), or NULL
	uint32_t       shadowVehicleFrame;
	bool           shadowVehicleFlipX;
	const AnimSet* shadowBlobSet; // ShadowTypes Blob / Reticle: this sprite (FX\Proto_shadow, FX\FlyingPosition) at the
	uint32_t       shadowBlobFrame; // shadow's place instead of the silhouette (in the shadows' layer at 75% like the
	float          shadowBlobScale; // others; a blob scaled, a reticle not)
	bool           shadowReticle;
	const struct StageMask* shadowMask; // its shadow drawn through this mask (the Statue's), or NULL
	bool           shadowFromPit; // (ShadowRenderer.ForceShadowFromPit: drawn though it's below 0)
	float          floorHeight;
	bool           shadowFlipY;   // (its shadow source's VerticalFlipped: a projectile's)
	bool           hasShadowZ;    // its shadow's object height shadowZ instead of z (Knucklehead's pinned to its floor)
	float          shadowZ;
	float          shadowDX, shadowDY; // its shadow's place this far from (x, y) (a pickup's: its position's, the
	                                   // sprite's AnimationOffset left out)
	bool           hasShadowFrame; // the shadow drawn from shadowFrame instead of frame (ShadowOverrideAnimation)
	uint32_t       shadowFrame;
	const AnimSet* boardSparkSet; // its board's back spark (Character.RenderFlat: before the board), or NULL
	uint32_t       boardSparkFrame;
	float          boardSparkX, boardSparkY;
	const AnimSet* boardSet;      // its board (riding, RenderFlat): drawn flat with the shadows, at boardX/boardY, or NULL
	uint32_t       boardFrame;
	float          boardX, boardY;
	bool           boardFlipX;
	bool           clipped;       // only its part within [clipL, clipR) x [clipT, clipB) (world screen space), unflipped
	float          clipL, clipT, clipR, clipB;
	bool           beforeStageAnims; // (a listOrder stage's: its scene object comes before the stage's own on its layer)
} StageActor;

// The Puddle shader's masks (tools/pack_masks.py: level/<Stage>_<kind>.t3x and .txt): the game's map of where its
// ripples (or the Statue's shadows) may show, laid over the playfield (its width across the map's); what's drawn between
// stageMaskBegin and stageMaskEnd only shows where the map is clear (the depth buffer: the map's blocked pixels marked,
// then put back)
typedef struct StageMask {
	C3D_Tex tex;
	int     w, h;   // the map's own size (in the texture's top left)
	float   sx, sy; // the playfield's pixels per map pixel
	bool    ok;
} StageMask;
bool stageMaskLoad(StageMask* m, const char* base, float playfieldW);
void stageMaskFree(StageMask* m);
void stageMaskBegin(const StageMask* m, float viewX, float viewY);
void stageMaskEnd(const StageMask* m, float viewX, float viewY);
// A hook drawn in the stage's flat pass, just under its shadows (the puddles' ripples), or NULL
void stageSetFlatHook(void (*hook)(void* ctx, float viewX, float viewY), void* ctx);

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
// How far a frame reaches from its origin along X, either way (flipped or not), or in any direction (turned): its
// pieces are all within its rectangle (every set's are, pack_anims.py's trimming)
float stageFrameReach(const AnimSet* set, uint32_t frame, bool turned);
// Whether something reaching that far from x can reach the screen's columns with the view at viewX (each eye's shift
// and the pieces' rounding to spare). stageDraw leaves out the actors that can't.
bool stageReachesScreen(float x, float reach, float viewX);
// The port's stereoscopic 3D: the eye stageDraw draws for, its side times the 3D slider (-1 to 1: the left eye's
// negative), each layer moved by its depth; 0: the plain picture.
void stageSetStereo(float eye);
// Whether it's built in (make STEREO3D=1; off by default)
#ifdef STEREO_3D
#define STEREO_3D_ON 1
#else
#define STEREO_3D_ON 0
#endif
