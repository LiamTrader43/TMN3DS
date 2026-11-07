// Playfield collision for bodies moving over a stage heightmap. Pure C with no 3DS dependencies, so it
// is also built on the PC by tools/physics_test, which checks it against traces of the original game.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
	float x, y, z;
} Vec3;

// A body's collision box relative to its position, in pixels.
typedef struct {
	int x, y, w, h;
} BodyBox;

// A value per cell in each array, kept in strips of 32 cells (a stage's are mostly the same strips over and over: each
// is kept once): cell i's is at the array's [(strips[i >> 5] << 5) | (i & 31)], its strips in `strips` (the map*
// functions below read them).
typedef struct {
	int             width, height, tileSize;
	const int16_t*  heights;          // ground height
	const uint16_t* flags;            // heightmap flags (TSTG_HM_*)
	const int16_t*  pitHeights;       // pit detection height
	const uint16_t* tileMasks;        // collision tile flags
	const uint16_t* tileMasksFlipped; // ...with the tile's horizontal flip applied
	const uint8_t*  tileIds;          // the collision tiles' ids (Tile.TileID; NULL: none known)
	const uint16_t* strips[6];        // each array's, in that order
	// (tileSize a power of two, as every stage's is: dividing by it is multiplying by tileInverse, or shifting by
	// tileShift, the same results without the Old 3DS's slow divisions; physicsReadMap sets them)
	bool            tilePow2;
	int             tileShift;
	float           tileInverse;
} CollisionMap;

enum { MAP_HEIGHTS, MAP_FLAGS, MAP_PIT_HEIGHTS, MAP_TILE_MASKS, MAP_TILE_MASKS_FLIPPED, MAP_TILE_IDS };

static inline int mapCell(const CollisionMap* m, int array, int i) { return (int)m->strips[array][i >> 5] << 5 | (i & 31); }
static inline int16_t mapHeight(const CollisionMap* m, int i) { return m->heights[mapCell(m, MAP_HEIGHTS, i)]; }
static inline uint16_t mapFlags(const CollisionMap* m, int i) { return m->flags[mapCell(m, MAP_FLAGS, i)]; }
static inline int16_t mapPitHeight(const CollisionMap* m, int i) { return m->pitHeights[mapCell(m, MAP_PIT_HEIGHTS, i)]; }
static inline uint16_t mapTileMask(const CollisionMap* m, int i) { return m->tileMasks[mapCell(m, MAP_TILE_MASKS, i)]; }
static inline uint16_t mapTileMaskFlipped(const CollisionMap* m, int i)
{
	return m->tileMasksFlipped[mapCell(m, MAP_TILE_MASKS_FLIPPED, i)];
}
static inline uint8_t mapTileId(const CollisionMap* m, int i) { return m->tileIds[mapCell(m, MAP_TILE_IDS, i)]; }

// A stage file's heightmap (stage_format.h: each array's strips) at p, width x height cells of tileSize pixels, into
// *m (its arrays point into it); returns where it ends
const uint8_t* physicsReadMap(CollisionMap* m, int width, int height, int tileSize, const uint8_t* p);

// What a body ran into this frame, as the game's RigidBody records it.
typedef struct {
	Vec3 correction;   // RigidBody.PlayfieldCollision: how far the playfield pushed the body on each axis
	Vec3 camera;       // RigidBody.CameraCollision: how far camera collision moved it
	bool landed;       // the Z pass put the body on the ground
	bool insidePit;
	uint16_t type;      // RigidBody.PlayfieldCollisionType: the masks of the tiles that pushed it (PHYSICALS: the map's edges)
	bool hasPassiveSpeed; // RigidBody.PlayfieldPassiveSpeed set: landed on a speed modifying tile (a conveyor)
	Vec3 passiveSpeed;
} CollisionResult;

// Ground height (and flags) under a ground-plane point, splitting diagonal cells along their diagonal.
int16_t physicsHeightAt(const CollisionMap* map, float x, float y, uint16_t* flags);
// The pit detection height of the cell physicsHeightAt reads (HeightmapInfo.PitDetectionHeight).
int16_t physicsPitHeightAt(const CollisionMap* map, float x, float y);

// Height of the highest ground cell under a body's box (its corners, plus its center for boxes larger
// than a cell). Walls report their wall height.
int16_t physicsFloorHeight(const CollisionMap* map, BodyBox box, float x, float y);

// A body's floor height as the game tracks it after each frame: the floor under its box shrunk by a
// pixel on each side, but never above the body itself.
float physicsBodyFloorHeight(const CollisionMap* map, BodyBox box, Vec3 pos);

// The camera frame that keeps a body on screen, and how far inside it the body is held.
typedef struct {
	int x, y, w, h;
	int marginX, marginY;
	bool ignoreTop, ignoreBottom; // RigidBody.CollideWithCameraBoundaryTop/Bottom turned off
} CameraBounds;

// Keeps a body inside the camera bounds: its box, placed at its floor height (so jumping doesn't
// count), is held between the sides, and its top edge between the top and bottom. ownerZ is the height
// of the object that owns the body, which the game only updates after collision: for a moving actor
// it is still last frame's height, which shifts the box by this frame's vertical movement.
// Sets result->camera to the movement when given.
Vec3 physicsCameraCollision(BodyBox box, Vec3 pos, float floorHeight, float ownerZ, const CameraBounds* camera,
                            CollisionResult* result);

// One frame of a body's movement after its displacement step, in the game's order: camera collision on
// the displaced position (skipped when camera is NULL: the body isn't colliding with the camera), then
// playfield collision from where it was, twice. Updates *floorHeight and fills *result from scratch.
// ownerZ: see physicsCameraCollision.
Vec3 physicsStepBody(const CollisionMap* map, BodyBox box, Vec3 before, Vec3 displaced, float ownerZ,
                     const CameraBounds* camera, float* floorHeight, CollisionResult* result);

// physicsStepBody/physicsCollide for bodies that can leave the map's sides (RigidBody.CollideWithBoundaryX/Y off).
Vec3 physicsStepBodyEx(const CollisionMap* map, BodyBox box, Vec3 before, Vec3 displaced, float ownerZ,
                       const CameraBounds* camera, bool boundaryX, bool boundaryY, float* floorHeight,
                       CollisionResult* result);
// RigidBody.IgnoreWalls for the collisions that follow (CanCollideWithTileOnAxis: no walls, only floors)
void physicsSetIgnoreWalls(bool ignore);
// The colliding body's displacement speed for the next collisions (a conveyor pushes it its way; only once it's
// landed while falling); zero again after (none).
void physicsSetBodySpeed(Vec3 speed);
Vec3 physicsCollideEx(const CollisionMap* map, BodyBox box, Vec3 start, Vec3 target, bool boundaryX, bool boundaryY,
                      CollisionResult* result);

// Resolves a move from `start` toward `target` against the map and returns where the body ends up.
// Movement is swept in sub-steps no longer than a cell, one axis at a time (X, Y, then Z): the body can
// step down freely, can only enter higher cells once it is at their height, slides along diagonal walls,
// and lands on the ground when falling onto it. Adds to *result (the game accumulates over a frame's passes).
Vec3 physicsCollide(const CollisionMap* map, BodyBox box, Vec3 start, Vec3 target, CollisionResult* result);

// RigidBody.FindFloorHeight3D: the highest cell under the box's corners (and center, for boxes larger
// than a cell), with that cell's flags. *empty is set when no cell was above height 0 (the game then
// returns its shared empty value: height 0, floor).
int16_t physicsFindFloor(const CollisionMap* map, BodyBox box, float x, float y, uint16_t* flags, bool* empty);
