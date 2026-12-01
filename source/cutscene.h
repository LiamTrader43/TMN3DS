// Cutscenes (Paris.Engine.Cutscenes): a CutscenePlayer object plays a Cutscene, a list of actions run in order
// (a blocking action holds the ones after it until it's done) on its cast: scene objects found by name, the
// players, and animations or text of its own. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "camblock.h"
#include "scene.h"
#include "../include/level_format.h"

typedef struct {
	const LvlCutsceneCast* data;
	SceneObject*           obj;      // a GameObject cast's object, or a player cast's player (NULL if none)
	bool                   visible;  // CutsceneCast.IsVisible
	float                  alpha;
	Vec3                   pos;      // an animation or text cast's own position
	Vec3                   offset;
	Animator               anim;     // an animation cast's animator
	bool                   flipped;  // an animation cast's
} CutsceneCast;

typedef struct {
	bool    started;    // CutsceneAction.IsStarted
	float   timer;
	Vec3    start, end; // EasingTranslation; Hop
	int     loopCounter;
	uint8_t bgStart[4], fgStart[4]; // FadePlayfieldAmbientColors (its start colors, which it changes)
	uint8_t colorStart[3];          // ColorFade: its cast's animator color (RGB) as it started
	bool    startsSet;
	// Hop: its phase, animations, and its SplinePositionTween
	int     hopPhase;
	int     hopAnims[5];   // antic, jump, peak, fall, land (-1: none)
	Vec3    hopControl, hopPos;
	float   hopTimer, hopDuration, hopProgress;
	float   zoomStart; // ZoomAnimation: its cast's scale as it started
	// Hop's Target / SpawnPlayer's SpawnTargetPosition set while playing (survival's manager moves its intro's)
	bool    overridePos;
	Vec3    overrideTarget;
} CutsceneActionState;

typedef struct CutscenePlayer {
	WaveProxy                proxy;     // first: the wave-blocking state camera blocks read
	const LvlCutscenePlayer* data;
	const LvlCutscene*       cs;
	const LvlCutsceneCast*   castData;
	const LvlCutsceneAction* actionData;
	const LvlCutsceneVO*     vos;
	Scene*                   scene;
	int                      state;     // 0 idle, 1 playing, 2 finished
	float                    time;
	CutsceneCast*            casts;
	CutsceneActionState*     actions;
	int                      current;   // the action the cutscene waits on (its enumerator's), or -1
	bool                     running;   // the enumerator exists (Cutscene.IsDone is its absence)
	bool                     waitUntilReady;
	bool                     canSendCutsceneLock; // the cutscene's (the player's, copied on reset)
	bool                     lockOwner;
	int                      loopingSounds[4]; // Cutscene.LoopingSounds: played again every tick
	int                      loopingCount;
} CutscenePlayer;

// The level's cutscene data, for the players to look theirs up in.
typedef struct {
	const LvlCutscene*       cutscenes;
	const LvlCutsceneCast*   casts;
	const LvlCutsceneAction* actions;
	const LvlCutsceneVO*     vos;
} CutsceneLibrary;

// The level's animation sets by path, for animation casts.
typedef const AnimSet* (*CutsceneSetLoader)(const char* path);

void cutscenePlayerInit(CutscenePlayer* cp, const LvlCutscenePlayer* data, const CutsceneLibrary* lib, const LvlObject* obj,
                        CutsceneSetLoader loadSet, Scene* s);
void cutscenePlayerFree(CutscenePlayer* cp);
// Cutscene.Init: every cast finds its object (once the scene has all of them).
void cutscenePlayerResolve(CutscenePlayer* cp);
bool cutscenePlayerIsPlaying(const CutscenePlayer* cp);
// CutscenePlayer.IsDone: its cutscene has played out.
bool cutscenePlayerIsDone(const CutscenePlayer* cp);
// CutscenePlayer.Start: its cutscene plays
void cutscenePlayerStart(CutscenePlayer* cp);

// Player.DetectCutsceneLock: the first active cutscene player playing one that locks the players (NULL if none).
SceneObject* cutsceneDetectLock(Scene* s);

// EasingTranslationAction's easing: from `from` to `to` at step (0..1) with an EASING_TYPES type and direction
// (tools/level_format.py).
float cutsceneEase(float from, float to, double step, int type, int dir);

// Scene2d.GetGameObject2dByName: the first object in the scene's list with that name.
SceneObject* sceneFindByName(Scene* s, const char* name);
