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
	// (What its tick and post-tick read each frame, in the cache line after the character's (with its class's turn
	// animation, cls's first field): the flags its level data never changes copied here at its init.)
	const LvlBreakable* data;
	int                 pendingStateChange;  // -1: none
	float               bumpCooldown;
	bool                hasLanded, destroyOnLanding;
	bool                bumpEnabled, isBalloon, isGroundDud, isShredderClone, isTurret, isMovingTurret; // (data's)
	CharClass           cls;
	const AttackStats*  attackOnDeath, *attackOnDeath2;
	SceneObject*        deathInstigator;
	// Its bump (bumpCooldown above)
	float               bumpBaseSpeed[2], bumpDirection[2], bumpBounceAngleOffset, bumpBlinkAwayDelay;
	int                 bumpBounceCounter, bumpBounceMaxCount;
	// BalloonMiniGame: its balloon (on the pump's first anchor, growing as the pump's hurt) and whether its minigame
	// has started (MiniGameStarted)
	Animator            balloon;
	bool                miniGameStarted;
	// MetalheadGroundDud: its countdown, and whether it went off (rather than being knocked back)
	float               detonateTimer;
	bool                wasDetonated;
	const AttackStats*  dudDeflectAttack;
	// Turret: its attack (melee: its animation's boxes; else a projectile) and the time till the next
	const AttackStats*  turretAttack;
	float               turretTimer;
	float               movementDir[2];   // MovingTurret._movementDir
	// SuperShredderClone: its creator (Super Shredder), its index among his spots, its shots' timer and extra delay
	struct Enemy*       cloneCreator;
	int                 cloneIndex;
	float               cloneShootTimer, cloneExtraShootDelay;
	const AttackStats*  cloneProjectileAttack;
	StillCollision      still CACHE_ALIGNED; // (Character.still; on its own cache lines)
} Breakable;

void breakableInit(Breakable* b, const LvlBreakable* data, const LvlObject* obj, const AnimSet* set,
                   const AttackList* attacks, Scene* s);
bool breakableIsBlockingWave(const Breakable* b);
// GameObject2d.JustSpawned for a pooled breakable (MetalheadGroundDud: its spawn animation first)
void breakableJustSpawned(Breakable* b, Scene* s);
// MetalheadGroundDud.Detonate: it goes off (doing damage or not)
void breakableDetonate(Breakable* b, Scene* s, bool canDoDamage);
bool breakableIsGroundDud(const SceneObject* o);
bool breakableIsShredderClone(const SceneObject* o);
// Breakable.Kill (SuperShredderClone's: its sparks fade too)
void breakableKill(Breakable* b, Scene* s);
// Survival (CleanupAfterArena): a turret, and whether it's down (IsKO)
bool breakableIsTurret(const Breakable* b);
bool breakableIsKO(const Breakable* b);
// SuperShredderClone.Despawn: gone (its sparks fade)
void breakableCloneDespawn(Breakable* b, Scene* s);
