// The game's pickups (Paris.Game.Actor.Pickup, BoxPickup and the pizzas): a player walking over one collects it a
// moment later (a pizza heals, a score pickup scores). Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "physics.h"
#include "scene.h"
#include "../include/level_format.h"

struct Player;

typedef struct Pickup {
	SceneObject      obj;
	const LvlPickup* data;
	Scene*           scene;
	Animator         anim;
	Animator         steam;          // BoxPickup's steam over an opened box
	bool             visible;        // AnimatedGameObject.Visible
	Vec3             animOffset;     // its shake (drawing only)
	uint8_t          state;          // Idle, Collected, HeldByNPC, then PartyPizza's WaitForGameLoad and Morph
	bool             stateChanged;
	float            localTimer;
	// Pickup
	bool             shook;
	float            shakeTimer, shakeDirection, flashIdleTimer;
	struct Player*   targetPlayer;
	bool             hasApplied, pickupDisabled, disablePickupUntilLanding, isAnonymous;
	// BoxPickup
	bool             isOpening, isOpened, steamActive;
	float            timeOpened;
	// Its body's passive push (an autoscroll stage carries it along)
	Vec3             passiveSpeed;
	// Its body (RigidBody): moved only while it has a displacement (thrown, or with gravity)
	bool             bodyEnabled;
	Vec3             speed, accel, maxSpeed, previousPos;
	CollisionResult  col;
	// FlyingPizza
	bool             wasVisibleOnScreen;
	// PartyPizza
	bool             isPartyForm;
	int              previousPlayerCount;
	float            morphTimer;
} Pickup;

void pickupInit(Pickup* p, const LvlPickup* data, const LvlObject* obj, const AnimSet* set, Scene* s);
// RigidBody.Tick for a pickup: its displacement and its passive push (the scroll's, once) move it, against the
// playfield
void pickupMove(Pickup* p, float dt);
// IHeldItem.ThrowItem: off it goes with this displacement, not to be picked up until it lands
void pickupThrow(Pickup* p, Vec3 accel, Vec3 speed, Vec3 maxSpeed);
// IHeldItem.HoldItem's part: its body off, held (the link is set by the holder)
void pickupHold(Pickup* p);
// Pickup.ShouldRenderFlash: drawn again in its flash palette this frame.
bool pickupShouldRenderFlash(const Pickup* p);
