// The game's CameraBlockTrigger (an arena lock: when the camera reaches it, the camera stays inside its
// zone while waves of enemies come in; once the last wave is beaten the camera moves on), and the part of
// BeatEmUpCamera that triggers them. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "scene.h"
#include "../include/level_format.h"

#define CAMBLOCK_MAX_CONTENT 64
#define CAMBLOCK_MAX_WAVES   32

// CameraBlockTrigger's FSM
enum { CAMBLOCK_IDLE, CAMBLOCK_ACTIVATING, CAMBLOCK_ACTIVE, CAMBLOCK_DONE };

// The level's object groups (wave contents): member object indices.
typedef struct LevelGroups {
	const LvlGroup* groups;
	const int32_t*  members;
	int             groupCount;
} LevelGroups;

typedef struct CamBlock {
	SceneObject        obj;
	const LvlCamBlock* data;
	const LvlWave*     waves;          // data->waveCount of them
	const LvlWave*     endBlocks;      // data->endBlockCount: EndOfBlockActivation (group, startActive)
	const LevelGroups* groups;
	uint8_t            state;
	int                currentWaveIndex;
	SceneObject*       content[CAMBLOCK_MAX_CONTENT];
	int                contentCount;
	float              delayNextWaveTimer;
	bool               forceDelayNextWave;
	float              localTimer;
	bool               hasPlayedIntroWave;
	int                difficulty;     // WaveDifficulty bit for the player count
	bool               disabled[CAMBLOCK_MAX_WAVES];
	bool               duplicate[CAMBLOCK_MAX_WAVES];
	bool               debugDisabled;
	bool               managedManually; // IsManagedManually (the level's; survival's manager turns it on and off)
} CamBlock;

void camBlockInit(CamBlock* b, const LvlCamBlock* data, const LvlWave* waves, const LvlWave* endBlocks,
                  const LevelGroups* groups, const LvlObject* obj, Scene* s);
bool camBlockDone(const CamBlock* b);       // CameraBlockTrigger.Done
// CameraBlockTrigger.TriggerBlock and ForceStartIntroWave (survival's manager starts its blocks by hand)
void camBlockTrigger(CamBlock* b, Scene* s);
void camBlockForceStartIntroWave(CamBlock* b, Scene* s);
// CameraBlockTrigger.GetCurrentDifficulty (WaveDifficulty: 1 One, 2 TwoOrThree, 4 FourOrMore)
int camBlockCurrentDifficulty(const Scene* s);
// GameInfo.DetectCutsceneSpawnAtEntrance's camera blocks: the cutscene player in the first wave of a block (one that
// starts active, isn't done) around the position, or NULL
SceneObject* camBlockEntranceCutscene(Scene* s, Vec3 pos);
void camBlockTrigger(CamBlock* b, Scene* s); // CameraBlockTrigger.TriggerBlock
void camBlockAddToWave(CamBlock* b, SceneObject* o); // CameraBlockTrigger.AddToWave
bool camBlockShouldCountWaveObject(const SceneObject* o); // CameraBlockTrigger.ShouldCountWaveObject

// The scene's camera as an object in the scene's list (BeatEmUpCamera): it triggers the camera blocks in
// path order as the camera reaches them, and lets go of a block once it's done.
typedef struct {
	SceneObject obj;
	CamBlock*   blocks[32];   // not yet triggered, sorted by path position
	int         blockCount;
	CamBlock*   active;       // BeatEmUpCamera.CameraBlock
	SceneObject* cutscene;    // BeatEmUpCamera._currentCutscene: the cutscene player playing (message 14)
} CameraObject;

void cameraObjectInit(CameraObject* c, const LvlObject* obj, Scene* s);
// After every camera block has joined the scene: BeatEmUpCamera.Reset's sorted list.
void cameraObjectCollectBlocks(CameraObject* c, Scene* s);

// Wave objects not ported yet (cutscene players, spawners...) whose wave-blocking state comes from
// elsewhere (the scene test supplies the game's): ICameraBlockWaveObject.
typedef struct {
	SceneObject obj;
	bool        blocking;     // IsBlockingWaveCompletion
	bool        isWaveObject; // implements ICameraBlockWaveObject at all
} WaveProxy;

void waveProxyInit(WaveProxy* w, const LvlObject* obj, bool isWaveObject, Scene* s);

// Object.Active's setter for the kinds in the scene.
void sceneSetActive(Scene* s, SceneObject* o, bool active);
