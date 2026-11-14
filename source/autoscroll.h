// The game's autoscroll stages (the third stage's chase on the boards): AutoScrollController (the camera stays put
// while the world scrolls by, carrying what's on the playfield along and dropping what falls behind),
// CameraBlockSequencer (the stage's camera blocks one after another, all where the first one is, their waves
// coming in from the scrolling edge) and AutoScrollArrangement (a wave object changing the scroll's speed and its
// backdrop). Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "scene.h"
#include "../include/level_format.h"

struct CamBlock;

// (The level format's arrays: AutoScrollController's layers, an arrangement's layer changes)
#define AUTOSCROLL_MAX_LAYERS 24
#define ARRANGEMENT_MAX_LAYER_CHANGES 8
_Static_assert(sizeof(((LvlAutoScroll*)0)->layers) == AUTOSCROLL_MAX_LAYERS * sizeof(LvlScrollLayer), "layers");
_Static_assert(sizeof(((LvlArrangement*)0)->layerChanges) == ARRANGEMENT_MAX_LAYER_CHANGES * sizeof(LvlLayerChange), "changes");

// The scrolling backdrop (AutoScrollLayer): a strip of sprites, each an animation of the layer's set, laid out
// along its repeat direction as the scroll brings them in (its own scroll goes by its parallax factor). Drawing
// only: the game logic never looks at it.
#define SCROLL_LAYER_MAX_SPRITES 12
typedef struct ScrollSprite {
	bool     active;
	float    pos[2];
	Animator anim;
} ScrollSprite;

typedef struct ScrollLayer {
	const LvlScrollLayer* info;
	const AnimSet*        set;     // NULL: not loaded (the tests), so it never spawns anything
	bool                  visible, repeatActive, transitionActive;
	float                 repeatDirection[2];
	const char*           animation;
	const char*           transitionAnimation;
	float                 initialPos[2], spawnOffset[2], pos[2], lastSpawnPos[2], repeatLength[2];
	ScrollSprite          sprites[SCROLL_LAYER_MAX_SPRITES];
	int                   spriteCount; // (the sprites made so far: inactive ones get reused)
} ScrollLayer;

// The scroll (AutoScrollController and its Vector3Displacement)
typedef struct AutoScroll {
	SceneObject          obj;
	const LvlAutoScroll* data;
	Vec3                 pos, speed, accel, maxSpeed;
	ScrollLayer          layers[AUTOSCROLL_MAX_LAYERS];
	int                  layerCount;
} AutoScroll;

void autoScrollInit(AutoScroll* a, const LvlAutoScroll* data, const LvlObject* obj, Scene* s);
// AutoScrollLayer.Init: the layers' animation sets (the game's drawing; without them the layers stay empty)
void autoScrollLoadLayers(AutoScroll* a, const AnimSet* (*load)(const char* path));

// A backdrop sprite to draw: its animation frame at a world position, on its layer's render priority
typedef struct ScrollSpriteDraw {
	const AnimSet* set;
	uint32_t       frame;
	float          x, y;
	const char*    priority;
} ScrollSpriteDraw;
// AutoScrollController.Render: the visible layers' active sprites, in drawing order. Returns how many.
int autoScrollSprites(const AutoScroll* a, ScrollSpriteDraw* out, int max);
// The scene's controller, if it has one (an autoscroll stage)
AutoScroll* sceneAutoScroll(const Scene* s);
// AutoScrollController.GetEffectiveScrollSpeed: how an object moving with the scroll at that factor goes
Vec3 autoScrollEffectiveSpeed(const AutoScroll* a, float factor);
// AutoScrollController.ProcessMessage(114): a RoomExit went (its sound; StopAutoScroll: the scroll slows to a stop)
void autoScrollOnRoomExit(AutoScroll* a, const LvlRoomExit* x, Scene* s);

// CameraBlockSequencer
#define SEQUENCER_MAX_BLOCKS 32
typedef struct Sequencer {
	SceneObject         obj;
	const LvlSequencer* data;
	struct CamBlock*    blocks[SEQUENCER_MAX_BLOCKS];
	int                 blockCount;
	int                 currentBlock;                     // _currentCamBlockId
} Sequencer;

// After every level object has joined the scene: CameraBlockSequencer.Init (the blocks go inactive).
void sequencerInit(Sequencer* q, const LvlSequencer* data, const LvlObject* obj, Scene* s);
void sequencerSetup(Sequencer* q, Scene* s);
// CameraBlockSequencer.GetLevelProgression (its blocks done so far, as a share)
float sequencerLevelProgression(const SceneObject* o);

// AutoScrollArrangement
enum { ARRANGEMENT_WAIT_FOR_ACTIVATION, ARRANGEMENT_FADING_OUT, ARRANGEMENT_FADED_OUT, ARRANGEMENT_FADING_IN,
       ARRANGEMENT_POST_WAIT };
typedef struct Arrangement {
	SceneObject           obj;
	const LvlArrangement* data;
	uint8_t               state;
	float                 stateTimer;
} Arrangement;

void arrangementInit(Arrangement* r, const LvlArrangement* data, const LvlObject* obj, Scene* s);

// VehicleSpawner: each player spawning rides what it gives (message 16)
typedef struct VehicleSpawner {
	SceneObject              obj;
	const LvlVehicleSpawner* data;
} VehicleSpawner;

void vehicleSpawnerInit(VehicleSpawner* v, const LvlVehicleSpawner* data, const LvlObject* obj, Scene* s);
