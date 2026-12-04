#include "camera.h"

#include <math.h>
#include <string.h>

// The game's camera movement settings (GameCamera2d.RestoreMovementSettings / RestoreFollowSettings).
#define MOVE_MIN_SPEED 100.0f
#define MOVE_MAX_SPEED 280.0f
#define MOVE_ACCEL     400.0f
#define PATH_ACCEL     400.0f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float signf(float v) { return (float)((v > 0) - (v < 0)); }

// Every position change goes through here (GameCamera2d.Position's setter): a camera block holds the frame
// inside its zone (unless the move is a reset), and the frame never leaves the playfield.
static void setPosition(StageCamera* c, float x, float y)
{
	// (The game's setter also means to force a reset after a long jump, but compares the position with
	// itself.)
	float px = c->x, py = c->y;
	if (c->forceReset) {
		px = x;
		py = y;
	}
	if (c->blocked && !c->takenOver) {
		// BeatEmUpCamera.ClampToCameraBlock
		const int* z = c->blockZone;
		if ((x < px && x < (float)z[0]) || (x > px && x + CAMERA_FRAME_W > (float)(z[0] + z[2])))
			x = px;
		if ((y < py && y < (float)z[1]) || (y > py && y + CAMERA_FRAME_H > (float)(z[1] + z[3])))
			y = py;
	}
	float maxX = fmaxf(0.0f, c->mapW - CAMERA_FRAME_W), maxY = fmaxf(0.0f, c->mapH - CAMERA_FRAME_H);
	c->x = clampf(x, 0.0f, maxX);
	c->y = clampf(y, 0.0f, maxY);
}

static int segmentCount(const StageCamera* c)
{
	return c->waypointCount > 1 ? c->waypointCount - 1 : 0;
}

// Point at a given progress (0..1) along the path.
static void pathPoint(const StageCamera* c, float ratio, float* x, float* y)
{
	float r = clampf(ratio, 0.0f, 1.0f);
	for (int i = 0; i < segmentCount(c); i++) {
		const CameraSegment* s = &c->segments[i];
		if (r >= s->startRatio && r <= s->endRatio) {
			float along = (r - s->startRatio) / (s->endRatio - s->startRatio) * s->length;
			*x = s->dirX * along + c->waypoints[i][0];
			*y = s->dirY * along + c->waypoints[i][1];
			return;
		}
	}
	*x = *y = 0;
}

void cameraInit(StageCamera* c, const float* path, int pathCount, float mapW, float mapH, float startX, float startY)
{
	memset(c, 0, sizeof(*c));
	c->mapW = mapW;
	c->mapH = mapH;
	if (pathCount > CAMERA_MAX_WAYPOINTS)
		pathCount = CAMERA_MAX_WAYPOINTS;
	c->waypointCount = pathCount;
	for (int i = 0; i < pathCount; i++) {
		c->waypoints[i][0] = path[i * 2];
		c->waypoints[i][1] = path[i * 2 + 1];
	}
	// Segment lengths, directions, and the share of the whole path each covers.
	for (int i = 1; i < pathCount; i++) {
		float dx = c->waypoints[i][0] - c->waypoints[i - 1][0], dy = c->waypoints[i][1] - c->waypoints[i - 1][1];
		float len = (float)sqrt((double)(dx * dx + dy * dy));
		c->pathLength += len;
		CameraSegment* s = &c->segments[i - 1];
		s->length = len;
		if (dx != 0 || dy != 0) {
			float inv = 1.0f / (float)sqrt((double)(dx * dx + dy * dy));
			s->dirX = dx * inv;
			s->dirY = dy * inv;
		}
	}
	for (int i = 0; i < segmentCount(c); i++) {
		c->segments[i].startRatio = i == 0 ? 0.0f : c->segments[i - 1].endRatio;
		c->segments[i].endRatio = c->segments[i].startRatio + c->segments[i].length / c->pathLength;
	}
	c->dragRatio = -1;
	c->forceReset = true; // (GameCamera2d: a new camera starts with a reset to come)
	setPosition(c, startX, startY);
}

// Projects the target onto the path ("line drag"): measures how far the target is from the line through
// the current path point, perpendicular to the current segment, and moves the progress by that distance
// (forward when the target is ahead). Stays within the current segment, stepping to the next/previous
// one at its ends.
static void dragAlongPath(StageCamera* c, float tx, float ty, float* ratioOut, float* px, float* py)
{
	float ratio = c->pathRatio;
	*px = c->x + CAMERA_FRAME_W / 2.0f;
	*py = c->y + CAMERA_FRAME_H / 2.0f;
	int segments = segmentCount(c);
	if (segments > 0) {
		if (c->dragRatio < 0) {
			c->dragRatio = c->pathRatio;
			for (int i = segments - 1; i >= 0; i--) {
				if (c->dragRatio >= c->segments[i].startRatio) {
					c->dragSegment = i;
					break;
				}
			}
		}
		const CameraSegment* s = &c->segments[c->dragSegment];
		float ax, ay;
		pathPoint(c, c->dragRatio, &ax, &ay);
		float nx = -s->dirY, ny = s->dirX;
		float along = (tx - ax) * nx + (ty - ay) * ny;
		float projX = along * nx + ax, projY = along * ny + ay;
		float offX = tx - projX, offY = ty - projY;
		float dist = (float)sqrt((double)(offX * offX + offY * offY));
		if (dist > 0.0f) {
			float move = dist - 0.0f;
			if (offX < 0.0f)
				move = -move;
			ratio += move / c->pathLength;
			ratio = clampf(ratio, s->startRatio, s->endRatio);
			if (ratio >= s->endRatio) {
				if (c->dragSegment < segments - 1)
					c->dragSegment++;
			} else if (ratio <= s->startRatio && c->dragSegment > 0) {
				c->dragSegment--;
			}
			pathPoint(c, ratio, px, py);
		}
	}
	c->dragRatio = ratio;
	*ratioOut = ratio;
}

// Picks where the camera wants to be: the point along the path closest to the target, approached at a
// limited speed and never backwards.
static void updateDestination(StageCamera* c, float dt, bool reset)
{
	if (c->waypointCount == 0) {
		// (no path: the camera block's zone centered, else where it is)
		if (c->blocked) {
			const int* z = c->blockZone; // (Rectangle.Center: whole pixels)
			c->destX = (float)(z[0] + z[2] / 2) - CAMERA_FRAME_W * 0.5f;
			c->destY = (float)(z[1] + z[3] / 2) - CAMERA_FRAME_H * 0.5f;
		} else {
			c->destX = c->x;
			c->destY = c->y;
		}
		return;
	}
	if (reset)
		c->dragRatio = -1;
	float ratio, px, py;
	dragAlongPath(c, c->targetX, c->targetY, &ratio, &px, &py);
	if (ratio < 0) {
		ratio = c->pathRatio;
		pathPoint(c, ratio, &px, &py);
	}
	if (!reset) {
		if (c->blocked)
			ratio = clampf(ratio, c->blockPathMin, c->blockPathMax);
		float delta = ratio - c->pathRatio;
		c->pathSpeed += (delta != 0 ? PATH_ACCEL : -PATH_ACCEL) * dt;
		c->pathSpeed = clampf(c->pathSpeed, 0.0f, MOVE_MAX_SPEED);
		float step = fabsf(c->pathSpeed * dt);
		ratio = c->pathRatio + clampf(delta * c->pathLength, -step, step) / c->pathLength;
		if (ratio < c->pathRatio && !c->blocked)
			ratio = c->pathRatio;
		pathPoint(c, ratio, &px, &py);
	}
	c->destX = px - CAMERA_FRAME_W * 0.5f;
	c->destY = py - CAMERA_FRAME_H * 0.5f;
	c->pathRatio = ratio;
	c->dragRatio = ratio;
}

// Moves toward the destination on each axis: accelerating, starting at a minimum speed when turning
// around, capped, and snapping once within a pixel or past it.
static void moveTowardDestination(StageCamera* c, float dt)
{
	float pos[2] = { c->x, c->y }, dest[2] = { c->destX, c->destY };
	float* speed[2] = { &c->speedX, &c->speedY };
	for (int i = 0; i < 2; i++) {
		float dir = signf(dest[i] - pos[i]);
		if (dir != 0 && *speed[i] != 0 && dir != signf(*speed[i]))
			*speed[i] = MOVE_MIN_SPEED * dir;
		*speed[i] += dir * dt * MOVE_ACCEL;
		*speed[i] = clampf(*speed[i], -MOVE_MAX_SPEED, MOVE_MAX_SPEED);
		pos[i] += *speed[i] * dt;
		float remaining = dest[i] - pos[i];
		if (signf(remaining) != dir || fabsf(remaining) <= 1.0f)
			pos[i] = dest[i];
	}
	setPosition(c, pos[0], pos[1]);
}

static void update(StageCamera* c, float dt)
{
	// BeatEmUpCamera.UpdatePosition: taken over by a cutscene, it stays where the cutscene puts it
	if (c->takenOver) {
		c->forceReset = false;
		return;
	}
	updateDestination(c, dt, c->forceReset);
	if (c->forceReset || dt == 0) {
		setPosition(c, c->destX, c->destY);
		c->forceReset = false;
	} else {
		moveTowardDestination(c, dt);
	}
}

// The camera follows the target's position raised by its floor height, so it tracks where the player
// stands on screen rather than how high they jump.
static void setTarget(StageCamera* c, float x, float y, float floorHeight)
{
	c->targetX = x;
	c->targetY = y - floorHeight;
}

void cameraClosestPathPoint(StageCamera* c, float x, float y, float* ratio, float* px, float* py)
{
	dragAlongPath(c, x, y, ratio, px, py);
}

void cameraAddTarget(StageCamera* c, float x, float y, float floorHeight)
{
	setTarget(c, x, y, floorHeight);
	// Adding a target more than a screen away snaps the camera to it.
	if (fabsf(x - c->x) > CAMERA_FRAME_W || fabsf(y - c->y) > CAMERA_FRAME_H) {
		c->forceReset = true;
		update(c, 0);
	}
}

void cameraStart(StageCamera* c, float x, float y, float floorHeight)
{
	cameraAddTarget(c, x, y, floorHeight);
	// ...and the stage start snaps it again.
	c->forceReset = true;
	update(c, 0);
}

void cameraUpdate(StageCamera* c, float x, float y, float floorHeight, float dt)
{
	setTarget(c, x, y, floorHeight);
	update(c, dt);
}

// GameCamera2d.GetAverageTargetsPosition (UseLegacyCameraAveraging: the beat 'em up camera's line drag): the middle
// of the box around the targets' points (playerCameraPoint's; one target: its point, exactly)
void cameraUpdateGroup(StageCamera* c, const float (*points)[2], int n, float dt)
{
	float minX = points[0][0], minY = points[0][1], maxX = minX, maxY = minY;
	for (int i = 1; i < n; i++) {
		minX = fminf(minX, points[i][0]), minY = fminf(minY, points[i][1]);
		maxX = fmaxf(maxX, points[i][0]), maxY = fmaxf(maxY, points[i][1]);
	}
	c->targetX = (maxX + minX) / 2.0f;
	c->targetY = (maxY + minY) / 2.0f;
	update(c, dt);
}

void cameraUpdateNoPlayer(StageCamera* c)
{
	c->forceReset = false; // (UpdatePosition with no targets: it stays where it is, its force reset spent)
}

void cameraUpdateNoTarget(StageCamera* c, float dt)
{
	c->targetX = c->x + CAMERA_FRAME_W / 2.0f;
	c->targetY = c->y + CAMERA_FRAME_H / 2.0f;
	update(c, dt);
}

void cameraSetBlock(StageCamera* c, const int zone[4], float pathMin, float pathMax)
{
	c->blocked = true;
	for (int i = 0; i < 4; i++)
		c->blockZone[i] = zone[i];
	c->blockPathMin = pathMin;
	c->blockPathMax = pathMax;
}

float cameraFlatRatio(const StageCamera* c, float x, float y)
{
	float best = 3.40282347e38f, along = 0, found = 0;
	bool any = false;
	for (int i = 1; i < c->waypointCount; i++) {
		float ax = c->waypoints[i - 1][0], ay = c->waypoints[i - 1][1];
		float vx = c->waypoints[i][0] - ax, vy = c->waypoints[i][1] - ay;
		float len = (float)sqrt((double)(vx * vx + vy * vy));
		float nx = vx, ny = vy;
		{
			float inv = 1.0f / (float)sqrt((double)(nx * nx + ny * ny));
			nx *= inv;
			ny *= inv;
		}
		float t = fabsf(nx) > fabsf(ny) ? (x - ax) / vx : (y - ay) / vy;
		if (t < 0)
			t = 0;
		else if (t > 1)
			t = 1;
		float px = ax + vx * t, py = ay + vy * t;
		float dx = x - px, dy = y - py;
		float d = (float)sqrt((double)(dx * dx + dy * dy));
		if (d < best) {
			best = d;
			found = along + len * t;
			any = true;
		}
		along += len;
	}
	return any ? found / c->pathLength : -3.40282347e38f;
}

void cameraSetPosition(StageCamera* c, float x, float y) { setPosition(c, x, y); }

void cameraSnapToClosestWaypoint(StageCamera* c, float x, float y)
{
	if (c->waypointCount < 2 || c->takenOver) // (a cutscene taking the camera over on its start: left alone)
		return;
	float best = 3.402823466e+38f, along = 0, acc = 0;
	bool found = false;
	for (int i = 1; i < c->waypointCount; i++) {
		float px = c->waypoints[i - 1][0], py = c->waypoints[i - 1][1];
		float vx = c->waypoints[i][0] - px, vy = c->waypoints[i][1] - py;
		float len = (float)sqrt((double)(vx * vx + vy * vy));
		float k = fabsf(vx / len) > fabsf(vy / len) ? (x - px) / vx : (y - py) / vy;
		k = k < 0 ? 0 : k > 1 ? 1 : k;
		float qx = px + vx * k, qy = py + vy * k;
		float d = (float)sqrt((double)((x - qx) * (x - qx) + (y - qy) * (y - qy)));
		if (d < best) {
			best = d;
			along = acc + len * k;
			found = true;
		}
		acc += len;
	}
	if (!found)
		return;
	float ratio = along / c->pathLength;
	c->forceReset = true;
	c->dragRatio = ratio; // (_lineDragRatio)
	c->pathRatio = ratio;
	// WaypointContainer.GetPosAtRatio
	float r = ratio < 0 ? 0 : ratio > 1 ? 1 : ratio, ox = 0, oy = 0;
	for (int i = 0; i < segmentCount(c); i++) {
		const CameraSegment* s = &c->segments[i];
		if (r >= s->startRatio && r <= s->endRatio) {
			float d = (r - s->startRatio) / (s->endRatio - s->startRatio) * s->length;
			ox = s->dirX * d + c->waypoints[i][0];
			oy = s->dirY * d + c->waypoints[i][1];
			break;
		}
	}
	setPosition(c, ox - CAMERA_FRAME_W * 0.5f, oy - CAMERA_FRAME_H * 0.5f);
	for (int i = segmentCount(c) - 1; i >= 0; i--) // (_lineDragSegment: the segment it's now on)
		if (c->dragRatio >= c->segments[i].startRatio) {
			c->dragSegment = i;
			break;
		}
}

void cameraEndTakeover(StageCamera* c)
{
	if (c->takenOver) {
		c->dragRatio = -1;
		c->pathRatio = cameraFlatRatio(c, c->x + CAMERA_FRAME_W / 2.0f, c->y + CAMERA_FRAME_H / 2.0f);
		c->pathSpeed = 0;
	}
	c->takenOver = false;
}

void cameraClearBlock(StageCamera* c)
{
	if (c->waypointCount > 0)
		c->pathRatio = cameraFlatRatio(c, c->x + CAMERA_FRAME_W / 2.0f, c->y + CAMERA_FRAME_H / 2.0f);
	c->blocked = false;
}

// ---- GameCamera2d (no path) ----

void plainCameraInit(PlainCamera* c, float mapW, float mapH)
{
	memset(c, 0, sizeof(*c));
	c->mapW = mapW;
	c->mapH = mapH;
	c->forceReset = true;
}

// The Position setter: ClampPositionToBoundaries (the playfield's size less the frame's)
static void plainSetPosition(PlainCamera* c, float x, float y)
{
	c->x = clampf(x, 0, fmaxf(0, c->mapW - CAMERA_FRAME_W));
	c->y = clampf(y, 0, fmaxf(0, c->mapH - CAMERA_FRAME_H));
}

void plainCameraUpdate(PlainCamera* c, const float (*targets)[2], int count, float dt)
{
	// AddTarget: the first one, more than a frame away from the camera's position, forces a reset
	if (count == 1 && c->targetCount == 0 &&
	    (fabsf(targets[0][0] - c->x) > CAMERA_FRAME_W || fabsf(targets[0][1] - c->y) > CAMERA_FRAME_H))
		c->forceReset = true;
	c->targetCount = count;
	if (count == 0) { // (!DoFollow)
		c->forceReset = false;
		return;
	}
	// UpdateTargetPosition: GetAverageTargetsPosition (their box's middle), the frame's middle at it out of the dead zone
	float minX = targets[0][0], maxX = minX, minY = targets[0][1], maxY = minY;
	for (int i = 1; i < count; i++) {
		minX = fminf(minX, targets[i][0]);
		maxX = fmaxf(maxX, targets[i][0]);
		minY = fminf(minY, targets[i][1]);
		maxY = fmaxf(maxY, targets[i][1]);
	}
	c->groupX = (maxX + minX) / 2.0f;
	c->groupY = (maxY + minY) / 2.0f;
	float gx = rintf(c->groupX) - CAMERA_FRAME_W / 2.0f, gy = rintf(c->groupY) - CAMERA_FRAME_H / 2.0f;
	float destX = c->x, destY = c->y;
	if (gx - c->x < -8)
		destX = gx + 8;
	else if (gx - c->x > 8)
		destX = gx - 8;
	float dy = gy - c->y;
	if (dy < -28)
		destY = gy + 28;
	else if (dy > 28)
		destY = gy - 28;
	c->lastVerticalDelta = dy;
	c->destX = destX;
	c->destY = destY;
	if (c->forceReset || dt == 0) {
		plainSetPosition(c, c->destX, c->destY);
		c->forceReset = false;
		return;
	}
	// ApplyCameraMovement
	float v[2] = { c->x, c->y }, dest[2] = { c->destX, c->destY }, *speed[2] = { &c->speedX, &c->speedY };
	for (int i = 0; i < 2; i++) {
		float s = signf(dest[i] - v[i]);
		if (s != 0 && *speed[i] != 0 && s != signf(*speed[i]))
			*speed[i] = 100 * s;
		*speed[i] = clampf(*speed[i] + s * dt * 400, -280, 280);
		v[i] += *speed[i] * dt;
		float left = dest[i] - v[i];
		if (signf(left) != s || fabsf(left) <= 1)
			v[i] = dest[i];
	}
	plainSetPosition(c, v[0], v[1]);
}

// Survival: SurvivalManager.StartWave's camera (ForceReset, at the block's zone's origin, UpdatePosition(0)); the
// manager takes the camera over for good (ShouldTakeOverCamera): it stays there
void cameraSurvivalPlace(StageCamera* c, float x, float y)
{
	c->forceReset = true;
	c->takenOver = true;
	setPosition(c, x, y);
	c->forceReset = false;
}
