// The game's Trigger3D: a zone that sets off its targets (ITrigger3DListener: falling light rigs) when a player
// (ITrigger3DActivator) walks into it.
#pragma once
#include <stdbool.h>

#include "scene.h"
#include "../include/level_format.h"

typedef struct {
	SceneObject         obj;
	const LvlTrigger3D* data;
	float               activationCooldownTimer;
	SceneObject*        selfTarget; // a SelfTriggerHazard's own trigger: its one target (data its own zone)
	LvlTrigger3D        own;
} Trigger3D;

void trigger3DInit(Trigger3D* t, const LvlTrigger3D* data, const LvlObject* obj, Scene* s);
// SelfTriggerHazard.InitTrigger: a new Trigger3D on the class's zone at the hazard, targeting it, added to the scene
// (unsaved) after taking the last one out.
void trigger3DInitSelf(Trigger3D* t, SceneObject* target, Rect zone, Range depth, Scene* s);
