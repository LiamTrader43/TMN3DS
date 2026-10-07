// The game's Breakable: a scene prop that breaks when hit (studio lights, cameras that fly off, a door that
// leaves a pizza). A Character underneath (NonPlayerCharacter in the game). Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "character.h"
#include "../include/level_format.h"

// Breakable's FSM
enum { BREAKABLE_IDLE, BREAKABLE_PRE_DEATH, BREAKABLE_DEATH, BREAKABLE_POST_DEATH, BREAKABLE_BUMPED, BREAKABLE_HELD_BY_NPC };

typedef struct Breakable {
	Character           c;               // must stay first
	CharClass           cls;
	const LvlBreakable* data;
	const AttackStats*  attackOnDeath, *attackOnDeath2;
	SceneObject*        deathInstigator;
	bool                hasLanded, destroyOnLanding;
	int                 pendingStateChange;  // -1: none
} Breakable;

void breakableInit(Breakable* b, const LvlBreakable* data, const LvlObject* obj, const AnimSet* set,
                   const AttackList* attacks, Scene* s);
bool breakableIsBlockingWave(const Breakable* b);
