// The game's BalloonMiniGameCoordinator (Paris.Game.Actor.ExoticGameplay): once its wave starts, a count down, then
// the balloon pumps (BalloonMiniGame breakables) can be hit; the first balloon to pop wins its hitter a thrown
// prize and ends the minigame, which held the wave up until then. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "breakable.h"
#include "camblock.h"
#include "scene.h"
#include "../include/level_format.h"

#define BALLOON_MAX_PUMPS 8

typedef struct BalloonCoordinator {
	WaveProxy  proxy;      // first: its wave-blocking state (IsBlockingWaveCompletion: until it's over)
	int        pickupPool; // PickupPath's pool (-1: none)
	uint8_t    state;      // Start, Playing, End
	float      localTimer;
	int        countDown;
	Breakable* pumps[BALLOON_MAX_PUMPS];
	int        pumpCount;
} BalloonCoordinator;

void balloonCoordinatorInit(BalloonCoordinator* b, const LvlObject* obj, Scene* s);
// Whether the scene object is a coordinator
bool balloonCoordinatorIs(const SceneObject* o);
// MainHUD's minigame title (returned) and count down (shown or not, and its number: 0 for Start!), as the
// coordinator's UpdateBalloonMiniGame messages leave them
bool balloonCoordinatorHUD(const SceneObject* o, bool* countDownVisible, int* countDown);
