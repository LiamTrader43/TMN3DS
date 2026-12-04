// The stage camera: follows the players along the stage's camera path, as in the original game. Pure C
// with no 3DS dependencies; tools/camera_test checks it against traces of the original game's camera.
//
// The camera's position is the top-left of its 480x270 frame (the game's resolution); gameplay, such as
// keeping players on screen, uses that frame. The 3DS shows a 400x240 window of it.
#pragma once
#include <stdbool.h>

#define CAMERA_FRAME_W 480
#define CAMERA_FRAME_H 270
#define CAMERA_MAX_WAYPOINTS 32

typedef struct {
	float startRatio, endRatio;
	float length;
	float dirX, dirY;
} CameraSegment;

typedef struct {
	// Setup
	float mapW, mapH;            // the playfield's size; the frame stays inside it
	int   waypointCount;
	float waypoints[CAMERA_MAX_WAYPOINTS][2];
	CameraSegment segments[CAMERA_MAX_WAYPOINTS];
	float pathLength;
	// State
	float x, y;                  // frame top-left
	float destX, destY;
	float speedX, speedY;
	float pathRatio;             // progress along the path, 0..1; only moves forward
	float pathSpeed;
	float dragRatio;             // where the line-drag projection last ended (-1 when reset)
	int   dragSegment;
	float targetX, targetY;      // the point being followed
	bool  forceReset;
	// The camera block (arena lock) holding the camera, if any: BeatEmUpCamera.CameraBlock
	bool  blocked;
	int   blockZone[4];          // x, y, w, h in the world
	float blockPathMin, blockPathMax;
	bool  takenOver;             // a cutscene moves the camera itself
} StageCamera;

// Sets up the camera for a stage. `path` holds pathCount (x, y) camera-center waypoints; (startX, startY)
// is the camera's position from the stage data.
void cameraInit(StageCamera* c, const float* path, int pathCount, float mapW, float mapH, float startX, float startY);

// Starts following a target (the player's position and floor height). Like the game when a stage
// starts, the camera snaps straight to it.
void cameraStart(StageCamera* c, float x, float y, float floorHeight);

// Adds the target (GameCamera2d.AddTarget): a target more than a screen away snaps the camera to it.
void cameraAddTarget(StageCamera* c, float x, float y, float floorHeight);

// Follows the target for one frame.
// GameCamera2d with no target to follow (GetAverageTargetsPosition): it aims at its own centre.
void cameraUpdateNoTarget(StageCamera* c, float dt);
void cameraUpdate(StageCamera* c, float x, float y, float floorHeight, float dt);
// Following several targets (n >= 1): their points (x, y less the floor), the middle of the box around them
void cameraUpdateGroup(StageCamera* c, const float (*points)[2], int n, float dt);

// Sets the frame's position (GameCamera2d.Position: a cutscene moving the camera as its cast).
void cameraSetPosition(StageCamera* c, float x, float y);
// BeatEmUpCamera.SnapToClosestWaypoint: on the path at the point closest to (x, y) (GetClosestPos, flat projection),
// centred there (a room's players coming in at its spawn point)
void cameraSnapToClosestWaypoint(StageCamera* c, float x, float y);
// The camera's update before anyone's in for it to follow: it holds (a pending force reset spent)
void cameraUpdateNoPlayer(StageCamera* c);
// A cutscene that took the camera over is over (BeatEmUpCamera on message 15): its path progress picks up
// again from the point nearest its center.
void cameraEndTakeover(StageCamera* c);

// Locks the camera to a camera block's zone (BeatEmUpCamera.TriggerCameraBlock).
void cameraSetBlock(StageCamera* c, const int zone[4], float pathMin, float pathMax);
// Releases it (BeatEmUpCamera.StopCamBlock): the path progress jumps to the point nearest the camera's
// center.
void cameraClearBlock(StageCamera* c);
// Survival: the camera at a wave's block (StartWave), taken over by the manager from then on
void cameraSurvivalPlace(StageCamera* c, float x, float y);
// WaypointContainer-based nearest point in flat projection (GetClosestPos, CameraProjectionMode.Flat).
float cameraFlatRatio(const StageCamera* c, float x, float y);

// The point on the path the camera's line-drag search reaches from (x, y) (BeatEmUpCamera.GetClosestPos
// in line-drag mode). Like the game, the search continues from where the last one ended, so this moves
// the camera's drag state.
void cameraClosestPathPoint(StageCamera* c, float x, float y, float* ratio, float* px, float* py);

// GameCamera2d itself (the How To Play's scene's: no path): it follows the middle of its targets' box (legacy
// averaging) out of a dead zone around the frame's middle (EngineSettings.CameraDeadzoneHorizontal: 8 across, 28 up
// and down), at MinSpeed 100, MaxSpeed 280, Accel 400, its position kept inside the playfield.
typedef struct {
	float mapW, mapH;
	float x, y;                  // frame top-left
	float destX, destY;
	float speedX, speedY;
	float lastVerticalDelta;
	float groupX, groupY;        // _groupTargetPosition
	int   targetCount;           // (last update's: a first target added)
	bool  forceReset;
} PlainCamera;

// A new one at (0, 0), its first update a force reset (the GameCamera2d constructor's)
void plainCameraInit(PlainCamera* c, float mapW, float mapH);
// UpdatePosition with its targets' points (each target's Position plus its collision rectangle's center, less its
// floor height: the active ones the camera should follow, count 0 for none). A first target more than a frame away
// forces a reset first (AddTarget).
void plainCameraUpdate(PlainCamera* c, const float (*targets)[2], int count, float dt);
