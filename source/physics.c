#include "physics.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

// Flag values shared with the stage format (the original game's playfield flags).
enum {
	FLAG_PHYSICALS = 0x0083,
	FLAG_MODIFY_SPEED = 0x0010,
	FLAG_PIT       = 0x0200,
	FLAG_DIAG_TLBR = 0x1000,
	FLAG_DIAG_TRBL = 0x2000,
	FLAG_DIAGONALS = FLAG_DIAG_TLBR | FLAG_DIAG_TRBL,
};

enum { AXIS_X, AXIS_Y, AXIS_Z };

typedef struct {
	float x, y;
} Vec2;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float* axisOf(Vec3* v, int axis) { return axis == AXIS_X ? &v->x : axis == AXIS_Y ? &v->y : &v->z; }
static float getAxis(Vec3 v, int axis) { return *axisOf(&v, axis); }
static int sign(float v) { return (v > 0) - (v < 0); }

// v / tileSize, as floats and as ints (rounded toward zero, like C's division): by a power of two, the same exactly
static inline float tileDiv(const CollisionMap* m, float v) { return m->tilePow2 ? v * m->tileInverse : v / m->tileSize; }
static inline int tileDivInt(const CollisionMap* m, int v)
{
	if (!m->tilePow2)
		return v / m->tileSize;
	return v >= 0 ? v >> m->tileShift : -(-v >> m->tileShift);
}

// ceil(v) as an int (v well within an int's range)
static inline int ceilInt(float v)
{
	int i = (int)v;
	return i + ((float)i < v);
}

// Heightmap cell for a ground-plane point. Rows are counted up from the bottom of the map, so a point
// exactly on a row boundary belongs to the row above (this matters at wall edges).
static void heightCell(const CollisionMap* m, float x, float y, int* tx, int* ty)
{
	float fromBottom = clampf(tileDiv(m, m->height * m->tileSize - y), 0, (float)(m->height - 1));
	*ty = m->height - 1 - (int)fromBottom;
	*tx = clampi(tileDivInt(m, (int)x), 0, m->width - 1);
}

// Index of the heightmap cell that describes the ground at a point. Diagonal cells are split along
// their diagonal; the far side belongs to the cell below.
static int heightIndex(const CollisionMap* m, float x, float y)
{
	int tx, ty;
	heightCell(m, x, y, &tx, &ty);
	int i = ty * m->width + tx;
	if (ty < m->height - 1 && (mapFlags(m, i) & FLAG_DIAGONALS)) {
		float cx = (float)(tx * m->tileSize), cy = (float)(ty * m->tileSize), ts = (float)m->tileSize;
		bool ownSide = (mapFlags(m, i) & FLAG_DIAG_TLBR) ? (y - cy) / ts * ts + cx < x
		                                              : (y - (cy + ts)) / -ts * ts + cx > x;
		if (!ownSide)
			i += m->width;
	}
	return i;
}

int16_t physicsHeightAt(const CollisionMap* m, float x, float y, uint16_t* flags)
{
	if (!m->width || !m->height) {
		if (flags)
			*flags = 0x0100;
		return 0;
	}
	int i = heightIndex(m, x, y);
	if (flags)
		*flags = mapFlags(m, i);
	return mapHeight(m, i);
}

int16_t physicsPitHeightAt(const CollisionMap* m, float x, float y)
{
	if (!m->width || !m->height)
		return 0;
	return mapPitHeight(m, heightIndex(m, x, y));
}

int16_t physicsFloorHeight(const CollisionMap* m, BodyBox box, float x, float y)
{
	if (!m->width || !m->height)
		return 0;
	int16_t best = INT16_MIN;
	bool haveCenter = box.w > m->tileSize || box.h > m->tileSize;
	float pts[5][2] = {
		{ box.x + box.w / 2 + x, box.y + box.h / 2 + y },
		{ box.x + x, box.y + y },
		{ box.x + box.w - 1 + x, box.y + y },
		{ box.x + x, box.y + box.h - 1 + y },
		{ box.x + box.w - 1 + x, box.y + box.h - 1 + y },
	};
	for (int i = haveCenter ? 0 : 1; i < 5; i++) {
		int16_t hgt = mapHeight(m, heightIndex(m, pts[i][0], pts[i][1]));
		if (hgt > best)
			best = hgt;
	}
	// Without a center sample the engine starts from an empty cell (height 0).
	return haveCenter ? best : (best > 0 ? best : 0);
}

// Whether the body, at height z, is stopped by cell (tx, ty) when moving along an axis: a higher cell
// than the one it comes from blocks unless the body is already at or above both.
static bool gIgnoreWalls;
static Vec3 gBodySpeed; // the colliding body's displacement speed (its playfield passive speed's direction)

void physicsSetBodySpeed(Vec3 speed) { gBodySpeed = speed; }

// CollisionMaskData.TILE_SPEED_MODIFIERS: a tile's speed added up, down, left and right (the rest: none)
static const float* speedModifier(int tileId)
{
	static const float none[4] = { 0, 0, 0, 0 };
	static const float mods[][4] = {
		[11] = { 0, 0, -60, -60 }, [12] = { 0, 0, 60, 60 },
		[19] = { 42.4f, 42.4f, -42.4f, -42.4f }, [20] = { -42.4f, -42.4f, 42.4f, 42.4f },
	};
	return tileId > 0 && tileId < (int)(sizeof(mods) / sizeof(mods[0])) ? mods[tileId] : none;
}
void physicsSetIgnoreWalls(bool ignore) { gIgnoreWalls = ignore; }

static bool cellBlocks(const CollisionMap* m, int tx, int ty, float z, int axis, float move)
{
	if (axis == AXIS_Z)
		return true;
	if (gIgnoreWalls)
		return false;
	int fx = tx - (axis == AXIS_X ? sign(move) : 0), fy = ty - (axis == AXIS_Y ? sign(move) : 0);
	if (fx < 0 || fx >= m->width || fy < 0 || fy >= m->height || tx < 0 || tx >= m->width || ty < 0 || ty >= m->height)
		return true;
	int16_t to = mapHeight(m, ty * m->width + tx), from = mapHeight(m, fy * m->width + fx);
	if (to <= from)
		return false;
	return !(z >= to && z >= from);
}

// How far a box must move back out of a cell it overlaps, along the direction of movement, and the
// point on the box's edge where it overlaps (used to slide along diagonal cells).
static Vec2 boxOverlap(Vec2 pos, BodyBox box, float left, float top, float right, float bottom, Vec2 move, Vec2* at)
{
	Vec2 depth = { 0, 0 };
	*at = (Vec2){ 0, 0 };
	if (move.x != 0) {
		float edge = move.x > 0 ? pos.x + box.x + box.w : pos.x + box.x;
		if (move.x > 0 ? edge > left : edge < right) {
			depth.x = (move.x > 0 ? left : right) - edge;
			at->x = edge;
		}
		if (depth.x != 0) {
			float boxTop = pos.y + box.y, boxBottom = boxTop + box.h;
			at->y = bottom - boxTop < boxBottom - top ? boxTop : boxBottom;
		}
	}
	if (move.y != 0) {
		float edge = move.y > 0 ? pos.y + box.y + box.h : pos.y + box.y;
		if (move.y > 0 ? edge > top : edge < bottom) {
			depth.y = (move.y > 0 ? top : bottom) - edge;
			at->x = pos.x;
			at->y = edge;
		}
		if (depth.y != 0) {
			float boxLeft = pos.x + box.x, boxRight = boxLeft + box.w;
			at->x = right - boxLeft < boxRight - left ? boxLeft : boxRight;
		}
	}
	return depth;
}

// Push-out depth for a body overlapping cell `cell`. Diagonal cells push back only to their diagonal,
// so a body moving into one slides along it. When moving horizontally, the diagonal direction comes
// from the heightmap cell describing the ground there (its flags: `groundFlags`).
static Vec2 cellOverlap(const CollisionMap* m, int cell, Vec2 pos, BodyBox box, Vec2 move, int tileX, int tileY,
                        uint16_t groundFlags)
{
	uint16_t mask = mapTileMaskFlipped(m, cell);
	float ts = (float)m->tileSize;
	float left = tileX * ts, top = tileY * ts, right = left + ts, bottom = top + ts;
	Vec2 at;
	Vec2 depth = boxOverlap(pos, box, left, top, right, bottom, move, &at);
	if (move.x != 0)
		mask = (mask & ~FLAG_DIAGONALS) | (groundFlags & FLAG_DIAGONALS);
	if (depth.x == 0 && depth.y == 0)
		return depth;
	if (mask & (FLAG_DIAG_TLBR | FLAG_DIAG_TRBL)) {
		// The diagonal runs from (left, top) to (right, bottom), or from (left, bottom) to (right, top).
		bool tlbr = mask & FLAG_DIAG_TLBR;
		float ox = left, oy = tlbr ? top : bottom, dx = right - left, dy = tlbr ? bottom - top : top - bottom;
		if (move.x != 0)
			depth.x = (at.y - oy) / dy * dx + ox - at.x;
		else
			depth.y = (at.x - ox) / dx * dy + oy - at.y;
	}
	return depth;
}

Vec3 physicsCollide(const CollisionMap* m, BodyBox box, Vec3 start, Vec3 target, CollisionResult* result)
{
	return physicsCollideEx(m, box, start, target, true, true, result);
}

Vec3 physicsCollideEx(const CollisionMap* m, BodyBox box, Vec3 start, Vec3 target, bool boundaryX, bool boundaryY,
                      CollisionResult* result)
{
	CollisionResult scratch = { 0 };
	CollisionResult* res = result ? result : &scratch;
	if (!m->width || !m->height)
		return target;
	const int ts = m->tileSize;
	Vec3 move = { target.x - start.x, target.y - start.y, target.z - start.z };
	const Vec3 heading = move; // original direction; `move` shrinks as collisions eat into it
	float length = sqrtf(move.x * move.x + move.y * move.y + move.z * move.z);
	const double startFloor = floor(start.z); // (where the body started, for every cell: coming down onto it)

	// Long moves are swept in steps of just under a cell.
	float stepFraction = 1;
	if (length > ts)
		stepFraction = fmaxf(fminf(1.0f, (ts - 1) / length), 0.01f);

	Vec3 pos = start;
	bool hit = false;
	for (float progress = 0; length > 0 && !hit && progress < 1; progress += stepFraction) {
		for (int axis = AXIS_X; axis <= AXIS_Z; axis++) {
			float amount = getAxis(move, axis) * fminf(1.0f, stepFraction + progress);
			if (amount == 0)
				continue;
			Vec3 prev = pos;
			*axisOf(&pos, axis) = getAxis(start, axis) + amount;

			// Cells the box sweeps through on this step.
			float sweepLeft = (move.x > 0 ? prev.x : pos.x) + box.x;
			float sweepRight = (float)(box.x + box.w) + (move.x < 0 ? prev.x : pos.x);
			float sweepTop = (move.y > 0 ? prev.y : pos.y) + box.y;
			float sweepBottom = (move.y < 0 ? prev.y : pos.y) + box.y + box.h;
			int x0 = clampi((int)tileDiv(m, sweepLeft), 0, m->width - 1);
			int x1 = clampi(ceilInt(tileDiv(m, sweepRight)) - 1, 0, m->width - 1);
			int y0 = clampi((int)tileDiv(m, sweepTop), 0, m->height - 1);
			int y1 = clampi(ceilInt(tileDiv(m, sweepBottom)) - 1, 0, m->height - 1);

			// Visit cells nearest the leading edge first.
			for (int r = y0; r <= y1; r++) {
				int ty = heading.y <= 0 ? y1 - (r - y0) : r;
				for (int c = x0; c <= x1; c++) {
					int tx = heading.x < 0 ? x1 - (c - x0) : c;

					// Probe the box's edge where it is in this cell (or the cell center inside the box).
					Vec2 probe = { (float)(tx * ts + ts / 2), (float)(ty * ts + ts / 2) };
					float boxLeft = box.x + pos.x, boxRight = box.x + box.w + pos.x;
					float boxTop = pos.y + box.y, boxBottom = pos.y + box.y + box.h;
					if (tx == x0) probe.x = boxLeft;
					else if (tx == x1) probe.x = boxRight;
					else if (heading.x < 0) probe.x = boxLeft;
					else if (heading.x > 0) probe.x = boxRight;
					if (ty == y0) probe.y = boxTop;
					else if (ty == y1) probe.y = boxBottom;
					else if (heading.y < 0) probe.y = boxTop;
					else if (heading.y > 0) probe.y = boxBottom;

					int cell = ty * m->width + tx;
					if (!cellBlocks(m, tx, ty, prev.z, axis, amount))
						continue;
					int ground = heightIndex(m, probe.x, probe.y);
					float groundHeight = mapHeight(m, ground);
					bool comingDown = startFloor >= (double)groundHeight && move.z < 0;
					do {
						if (!(groundHeight > pos.z))
							break;

						Vec3 push = { 0, 0, 0 };
						if (pos.z < groundHeight && axis == AXIS_Z && !(mapTileMask(m, cell) & FLAG_PIT))
							push.z = pos.z - groundHeight;
						if (pos.z < groundHeight && !comingDown) {
							Vec2 along = axis != AXIS_Z ? (Vec2){ axis == AXIS_X ? amount : 0, axis == AXIS_Y ? amount : 0 }
							                            : (Vec2){ move.x, move.y };
							Vec2 d = cellOverlap(m, cell, (Vec2){ pos.x, pos.y }, box, along, tx, ty, mapFlags(m, ground));
							push = (Vec3){ d.x, d.y, 0 };
							if (fabsf(getAxis(push, axis)) > fabsf(amount))
								*axisOf(&push, axis) = -amount;
						}
						if (push.x == 0 && push.y == 0 && push.z == 0)
							break;

						bool applied = false;
						if (axis == AXIS_Z) {
							if (push.z != 0) {
								if (pos.z < groundHeight) {
									res->correction.z = push.z;
									res->landed = true;
									res->type |= mapTileMask(m, cell);
								}
								if (move.z != 0) {
									pos.z = groundHeight;
									applied = true;
								}
							}
						} else if (getAxis(move, axis) != 0) {
							float p = getAxis(push, axis);
							*axisOf(&move, axis) += p;
							*axisOf(&pos, axis) += p;
							applied = true;
							// If the push lands the probe in a neighboring diagonal cell that also overlaps,
							// give up on this axis for the step (back to where the move started).
							Vec2 moved = probe;
							if (axis == AXIS_X) moved.x += p; else moved.y += p;
							int nx = clampi((int)moved.x / ts, 0, m->width - 1);
							int ny = (int)clampf((moved.y - pos.z) / ts, 0, (float)(m->height - 1));
							if (fabsf(p) < ts && (nx != tx || ny != ty)) {
								int hx, hy;
								heightCell(m, moved.x, moved.y, &hx, &hy);
								int neighbor = ny * m->width + nx;
								if (mapTileMask(m, neighbor) & FLAG_DIAGONALS) {
									Vec2 d2 = cellOverlap(m, neighbor, moved, box, (Vec2){ move.x, move.y }, hx, hy,
									                      mapFlags(m, ground));
									if (d2.x * d2.x + d2.y * d2.y != 0) {
										*axisOf(&pos, axis) = getAxis(start, axis);
										*axisOf(&move, axis) += p;
									}
								}
							}
							float* rec = axisOf(&res->correction, axis);
							if (fabsf(p) > fabsf(*rec)) {
								*rec += p;
								res->type |= mapTileMask(m, cell);
							}
						}
						hit |= applied;
					} while (0);
					// Landed coming down on a speed modifying tile (a conveyor): its push, the way the body goes
					if (comingDown && axis == AXIS_Z && pos.z == groundHeight && gBodySpeed.z < 0 && m->tileIds &&
					    (mapTileMask(m, cell) & FLAG_MODIFY_SPEED) == FLAG_MODIFY_SPEED) {
						const float* add = speedModifier(mapTileId(m, cell));
						res->hasPassiveSpeed = true;
						res->passiveSpeed = (Vec3){ gBodySpeed.x < 0 ? add[2] : add[3], gBodySpeed.y < 0 ? add[0] : add[1], 0 };
					}
				}
			}
		}
	}

	// Pit detection at the cell under the box's center.
	int cx = tileDivInt(m, (int)((box.x + box.h / 2) + pos.x)), cy = tileDivInt(m, (int)((box.y + box.h / 2) + pos.y));
	float centerX = (float)(cx * ts + ts / 2), centerY = (float)(cy * ts + ts / 2);
	int under = heightIndex(m, centerX, centerY);
	int px = clampi(tileDivInt(m, (int)(centerX + ts / 2)), 0, m->width - 1);
	int py = (int)clampf(tileDiv(m, centerY - fmaxf(pos.z, 0) + ts / 2), 0, (float)(m->height - 1));
	if ((mapTileMask(m, py * m->width + px) & FLAG_PIT) && (int)pos.z < mapPitHeight(m, under))
		res->insidePit = true;

	// Keep the box inside the map.
	float mapW = (float)(m->width * ts), mapH = (float)(m->height * ts);
	float right = (float)(box.x + box.w), bottom = (float)(box.y + box.h);
	if (boundaryX && pos.x + box.x < 0) {
		float d = -pos.x - box.x;
		res->type |= FLAG_PHYSICALS;
		res->correction.x = d;
		pos.x += d;
	}
	if (boundaryX && pos.x + right > mapW) {
		float d = -(pos.x + right - mapW);
		res->type |= FLAG_PHYSICALS;
		res->correction.x = d;
		pos.x += d;
	}
	if (boundaryY && pos.y + box.y < 0) {
		float d = -pos.y - box.y;
		res->type |= FLAG_PHYSICALS;
		res->correction.y = d;
		pos.y += d;
	}
	if (boundaryY && pos.y + bottom > mapH) {
		float d = -(pos.y + bottom - mapH);
		res->type |= FLAG_PHYSICALS;
		res->correction.y = d;
		pos.y += d;
	}
	return pos;
}

float physicsBodyFloorHeight(const CollisionMap* m, BodyBox box, Vec3 pos)
{
	BodyBox inner = { box.x + 1, box.y + 1, box.w - 2, box.h - 2 };
	float floorZ = physicsFloorHeight(m, inner, pos.x, pos.y);
	return floorZ < pos.z ? floorZ : pos.z;
}

Vec3 physicsCameraCollision(BodyBox box, Vec3 pos, float floorHeight, float ownerZ, const CameraBounds* cam,
                            CollisionResult* result)
{
	Vec3 moved = { 0, 0, 0 };
	int left = cam->x + cam->marginX, right = cam->x + cam->w - cam->marginX;
	int top = cam->y + cam->marginY, bottom = cam->y + cam->h - cam->marginY;
	float floorZ = floorHeight;
	if (floorZ < 0 || floorZ >= 32767)
		floorZ = pos.z;
	int boxLeft = (int)pos.x + box.x, boxRight = boxLeft + box.w;
	float ownerOffsetZ = ownerZ - pos.z;
	int boxTop = (int)(pos.y - floorZ - ownerOffsetZ) + box.y;
	if (boxLeft < left) {
		moved.x = (float)(left - boxLeft);
		pos.x = floorf(pos.x + moved.x);
	} else if (boxRight > right) {
		moved.x = (float)(right - boxRight);
		pos.x = floorf(pos.x + moved.x);
	}
	if (boxTop < top && !cam->ignoreTop) {
		moved.y = (float)(top - boxTop);
		pos.y = floorf(pos.y + moved.y);
	} else if (boxTop > bottom && !cam->ignoreBottom) {
		moved.y = (float)(bottom - boxTop);
		pos.y = floorf(pos.y + moved.y);
	}
	if (result)
		result->camera = moved;
	return pos;
}

Vec3 physicsStepBody(const CollisionMap* m, BodyBox box, Vec3 before, Vec3 displaced, float ownerZ,
                     const CameraBounds* camera, float* floorHeight, CollisionResult* result)
{
	return physicsStepBodyEx(m, box, before, displaced, ownerZ, camera, true, true, floorHeight, result);
}

Vec3 physicsStepBodyEx(const CollisionMap* m, BodyBox box, Vec3 before, Vec3 displaced, float ownerZ,
                       const CameraBounds* camera, bool boundaryX, bool boundaryY, float* floorHeight,
                       CollisionResult* result)
{
	CollisionResult scratch;
	CollisionResult* res = result ? result : &scratch;
	*res = (CollisionResult){ 0 };
	Vec3 pos = camera ? physicsCameraCollision(box, displaced, *floorHeight, ownerZ, camera, res) : displaced;
	pos = physicsCollideEx(m, box, before, pos, boundaryX, boundaryY, res);
	// The game resolves the playfield a second time after body-to-body pushes; with nothing pushing,
	// that pass only re-applies the map edges and pit detection.
	pos = physicsCollideEx(m, box, pos, pos, boundaryX, boundaryY, res);
	*floorHeight = physicsBodyFloorHeight(m, box, pos);
	return pos;
}

int16_t physicsFindFloor(const CollisionMap* m, BodyBox b, float x, float y, uint16_t* flags, bool* empty)
{
	int16_t height = 0;
	*flags = 0x0100;
	*empty = true;
	if (b.w > m->tileSize || b.h > m->tileSize) {
		height = physicsHeightAt(m, (float)(b.x + b.w / 2) + x, (float)(b.y + b.h / 2) + y, flags);
		*empty = false;
	}
	const int corners[4][2] = { { b.x, b.y }, { b.x + b.w - 1, b.y }, { b.x, b.y + b.h - 1 }, { b.x + b.w - 1, b.y + b.h - 1 } };
	for (int i = 0; i < 4; i++) {
		uint16_t f;
		int16_t h = physicsHeightAt(m, (float)corners[i][0] + x, (float)corners[i][1] + y, &f);
		if (h > height) {
			height = h;
			*flags = f;
			*empty = false;
		}
	}
	return height;
}

const uint8_t* physicsReadMap(CollisionMap* m, int width, int height, int tileSize, const uint8_t* p)
{
	*m = (CollisionMap){ .width = width, .height = height, .tileSize = tileSize };
	size_t strips = ((size_t)width * height + 31) / 32;
	const void* data[6];
	for (int k = 0; k < 6; k++) {
		uint32_t count;
		memcpy(&count, p, 4);
		p += 4;
		data[k] = NULL;
		if (!count) // (an array the stage doesn't have)
			continue;
		m->strips[k] = (const uint16_t*)p;
		p += (strips * 2 + 3) & ~(size_t)3;
		data[k] = p;
		p += ((size_t)count * 32 * (k == MAP_TILE_IDS ? 1 : 2) + 3) & ~(size_t)3;
	}
	m->heights = data[MAP_HEIGHTS];
	m->flags = data[MAP_FLAGS];
	m->pitHeights = data[MAP_PIT_HEIGHTS];
	m->tileMasks = data[MAP_TILE_MASKS];
	m->tileMasksFlipped = data[MAP_TILE_MASKS_FLIPPED];
	m->tileIds = data[MAP_TILE_IDS];
	if (tileSize > 0 && !(tileSize & (tileSize - 1))) {
		m->tilePow2 = true;
		m->tileShift = __builtin_ctz((unsigned)tileSize);
		m->tileInverse = 1.0f / (float)tileSize;
	}
	return p;
}
