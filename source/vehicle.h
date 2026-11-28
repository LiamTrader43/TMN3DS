// A character's ride on the autoscroll stages (Character's VehicleType part): its board's animator (idle, braking,
// jumping), the board's dust and spark effects, the rolling sound, and the walking/running helpers whose effects and
// animations depend on the ride. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "animdata.h"
#include "gametypes.h"
#include "../include/level_format.h"

struct Character;
struct Scene;
struct FX;
struct ParticleFX;

// VehicleAnimationState
enum { VEHICLE_ANIM_IDLE, VEHICLE_ANIM_BRAKE, VEHICLE_ANIM_JUMP };
// VehicleSparkType and VehicleSparkPhase
enum { VEHICLE_SPARK_BRAKE, VEHICLE_SPARK_HARD_BRAKE, VEHICLE_SPARK_SPRINT };
enum { VEHICLE_SPARK_START, VEHICLE_SPARK_LOOP, VEHICLE_SPARK_END };

typedef struct CharVehicle {
	bool               hasAnim;         // (first, beside its animator's flags: each tick and visibility check reads them)
	Animator           anim;            // _vehicleAnimator
	uint8_t            animState;       // _vehicleAnimationState
	float              brakeTime;
	bool               canSpawnFX;
	float              offset[2];       // _vehicleOffset
	bool               previousFacing;
	struct FX*         sparkFront, *sparkBack;
	float              deathTimer;
	bool               idleParticleActive;
	struct ParticleFX* idleParticle;
	bool               sparkParticleActive, sparkParticleStopping;
	float              sparkParticleTimer;
	struct ParticleFX* sparkParticle;
	bool               customAnim;      // _isCustomVehicleAnimatorAnim
	int                handlers;        // AnimMessageTriggered's handlers: one more each time its ride is set (never removed)
	// The board animator's facing and position, which only its drawing sets (RefreshVehicleAnimationForRender): until
	// it's first drawn, unflipped at the origin. Its anchors and frame rectangle (in the visibility zone) use them.
	bool               animFlipped;
	float              animPos[2];
} CharVehicle;

// The boards' animation sets (VehicleSpawner.Init loads them), by VehicleType.
void vehicleSetAnimSet(int type, const AnimSet* set);

// Character.HasFlyingVehicle: riding a hover board (it keeps its rider at the ground level, over pits too)
bool charHasFlyingVehicle(const struct Character* c);
// Character.VehicleType's setter: the ride's animator (from its idle state's animation)
void charSetVehicleType(struct Character* c, uint8_t type);
// Character.Reset's part (the ride it starts with, back to idle)
void charVehicleReset(struct Character* c);
// Character.PlayVehicleAnimation
void charPlayVehicleAnimation(struct Character* c, uint8_t state, bool keepFrame, float speed);
// Character.UpdateVehicle (in its tick): the board animates, kicks up dust, brakes when turning
void charUpdateVehicle(struct Character* c, struct Scene* s, float dt);
// Character.PostTick's part: the board's rolling sound
void charVehiclePostTick(struct Character* c, struct Scene* s);
// Character.SpawnVehicleSparkFX and DespawnVehicleSparkFX
void charSpawnVehicleSparkFX(struct Character* c, struct Scene* s, int type, int phase);
void charDespawnVehicleSparkFX(struct Character* c);
// Character.Active's setter, made inactive: the board's dust and sparks stop (and are let go)
void charVehicleOnDeactivated(struct Character* c);
// Character.IsVehicleDestroyed (riding and KO)
bool charIsVehicleDestroyed(const struct Character* c);
// Character.RefreshVehicleAnimationForRender: whether the board is drawn this frame; if so it faces as the character
// does (if its info allows) and moves to shadowPos (the shadow's screen position) plus its offset.
bool charVehicleRefreshForRender(struct Character* c, float shadowX, float shadowY);
// Character.GetVisibilityZone's part: the shown board's frame rectangle (false if it isn't shown)
bool charVehicleFrameRect(const struct Character* c, Rect* out);

// Character's walking and running helpers (their braking and sprinting sparks; the run's animations while riding)
void charStartWalking(struct Character* c, struct Scene* s);
void charUpdateWalking(struct Character* c, struct Scene* s);
void charEndWalking(struct Character* c, struct Scene* s);
// StartRunning: runAnim is GetRunAnim's (the character's own run when not riding)
void charStartRunning(struct Character* c, struct Scene* s, const char* runAnim);
void charUpdateRunning(struct Character* c, struct Scene* s);
void charEndRunning(struct Character* c, struct Scene* s);
// StartHandleRunToIdle (idleAnim: GetIdleAnim's) and UpdateHandleRunToIdle (true while the stop plays)
void charStartHandleRunToIdle(struct Character* c, const char* idleAnim);
bool charUpdateHandleRunToIdle(struct Character* c, const char* idleAnim);
// Character.GetRunAnim's ride part: the run while riding, else runAnim
const char* charVehicleRunAnim(const struct Character* c, const char* runAnim, const char* idleAnim);
