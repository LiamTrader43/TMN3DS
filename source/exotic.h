// Leatherhead's arena (Paris.Game.Actor): the LeatherheadTrap holes it burrows into for its whack-a-mole, and the
// LeatherheadFrogCoaster car rolling by behind the fight, throwing in a barrel or a pizza now and then. Pure C with no
// 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "character.h"
#include "scene.h"
#include "../include/level_format.h"

typedef struct LeatherheadTrap {
	SceneObject      obj;
	const LvlExotic* data;
	Animator         anim;
} LeatherheadTrap;

void leatherheadTrapInit(LeatherheadTrap* t, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s);
bool leatherheadTrapIsOpen(const LeatherheadTrap* t);
void leatherheadTrapOpen(LeatherheadTrap* t, float speed);
void leatherheadTrapClose(LeatherheadTrap* t);

typedef struct FrogCoaster {
	Character          c; // must stay first
	CharClass          cls;
	const LvlExotic*   data;
	struct Enemy*      boss;          // the scene's first boss
	Vec3               throwPosition; // the traps' center
	int                loopsUntilNextDrop, dropIndex;
	const LvlFrogDrop* dropInfo;
	bool               shouldDropItem, wasVisible;
	SceneObject*       heldItem;
} FrogCoaster;

void frogCoasterInit(FrogCoaster* f, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s);

// VacuumPortal (Stage 11): while open, the camera block's wave enemies knocked (or thrown) within its reach get sucked
// in; its wave starting shuts it down
typedef struct VacuumPortal {
	SceneObject      obj;
	const LvlExotic* data;
	Animator         anim;
	bool             open;
} VacuumPortal;

void vacuumPortalInit(VacuumPortal* p, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s);

// MouserFactory (Stage 12): a conveyor of hooks between two pulleys; now and then a mouser hangs from a hook, and every
// so often they're all dropped into the fight. It holds its wave up until it's let out all it may.
#define MOUSER_FACTORY_MAX 16
typedef struct MouserFactory {
	SceneObject      obj;
	const LvlExotic* data;
	Animator         gearLeft, gearRight, conveyor, hook;
	int              gearLeftRenderWidth, gearRightRenderWidth, conveyorRenderWidth, hookAmount;
	float            progress, dropTimer;
	struct Enemy*    spawned[MOUSER_FACTORY_MAX];
	int              spawnedCount, totalSpawned;
	float            rightGearX, rightGearY, hookPositionStartX, hookPositionBoundX;
	Rect             visibilityZone;
} MouserFactory;

void mouserFactoryInit(MouserFactory* f, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s);
// ICameraBlockWaveObject.IsBlockingWaveCompletion
bool mouserFactoryIsBlocking(const MouserFactory* f);

// SuperShredderFireLinkParticle (Stage 16): a spark one of Super Shredder's shadow-link clones throws at him, drifting
// there over three seconds (one of three looks, picked as it's spawned), fading out at the end
typedef struct FireLinkParticle {
	SceneObject      obj;
	const LvlExotic* data;
	Animator         anim;
	Vec3             start, end;
	float            timer;
	int              variant, cloneIndex;
} FireLinkParticle;

void fireLinkParticleInit(FireLinkParticle* p, const LvlExotic* data, const LvlObject* obj, const AnimSet* set, Scene* s);
void fireLinkParticleThrow(FireLinkParticle* p, Vec3 target);
void fireLinkParticleDeactivate(FireLinkParticle* p);

// IHeldItem: a breakable or pickup held (HoldItem: linked to its holder, its body off) and thrown (ThrowItem)
void heldItemHold(SceneObject* item, Scene* s, SceneObject* owner);
void heldItemThrow(SceneObject* item, Scene* s, Vec3 accel, Vec3 speed, Vec3 maxSpeed);
