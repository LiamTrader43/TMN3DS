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
} Trigger3D;

void trigger3DInit(Trigger3D* t, const LvlTrigger3D* data, const LvlObject* obj, Scene* s);
