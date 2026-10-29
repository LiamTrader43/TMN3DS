// The game's particle effects (Paris.Engine.Graphics: ParticleFX, ParticleSystem, ParticleEmitter, Particle):
// pooled objects whose emitters spawn animated particles (hit sparks, KO bursts, debris). Pure C with no 3DS
// dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "scene.h"
#include "../include/level_format.h"

// The level's particle data: projects and their flattened parts, with each particle pattern's animation set
// (NULL when it has none).
typedef struct {
	const LvlParticleProject*  projects;
	const LvlEmitterInstance*  emitterInstances;
	const LvlEmitterPattern*   emitterPatterns;
	const LvlParticleInstance* particleInstances;
	const LvlParticlePattern*  particlePatterns;
	const AnimSet* const*      patternSets;
} ParticleLibrary;

#define PARTICLE_MAX_ENTRIES 32

// ParticleInstanceEntry
typedef struct {
	bool      hasEnded;
	float     timer;
	int       spawnLoopCount;
	Vec3      currentOffset;
	bool      hasLastSpawnOffset, hasLastAngle;
	Vec3      lastSpawnOffset;
	AnglePair lastAngle;
} ParticleEntry;

typedef struct {
	const LvlEmitterInstance* instance;
	const LvlEmitterPattern*  pattern;
	Vec3          initialPosition, initialOffset, offset;
	bool          active, shouldRelease, stopped;
	float         timeAlive;
	ParticleEntry entries[PARTICLE_MAX_ENTRIES];
	int           entryCount;
} ParticleEmitter;

typedef struct {
	const LvlParticlePattern*  pattern;
	const LvlParticleInstance* instance;
	Animator  anim;
	float     animRotation;     // the animator's rotation (radians)
	bool      animFlipX, animFlipY;
	Vec3      initialPosition, initialRawSpawnOffset, initialOffset;
	AnglePair initialAngle;
	float     initialRotationDelay, speedRatio;
	bool      active, shouldRelease, flipped;
	bool      audioEnabled;     // the animator's AudioMessageEnabled (its pattern's)
	Vec3      offset;
	AnglePair angle;
	Vec3      dir;              // the direction angle gives, while hasDir (it seldom turns)
	Vec3      speed, maxSpeed, accel, gravitySpeed;
	AnglePair angularSpeed, angularMaxSpeed, angularAccel;
	bool      reachedMidSpeed, reachedEndSpeed, hasDir;
	float     accelDelay, rotation, rotationDelay;
	int       bounceCount, bounceLimit;
	int       state;
	int       idleLoopCounter;
	float     timeAlive, timeLimit, deathBlinkTimer;
} Particle;

typedef struct ParticleSystem {
	const ParticleLibrary*    lib;
	const LvlParticleProject* project;
	Scene*           scene;
	Vec3             initialPosition, position, passiveSpeed;
	bool             finished, shouldFinishWhenStopped, paused, flipped;
	AnglePair        angleOffset;
	ParticleEmitter* emitters;
	int              emitterCount, emitterCap;
	Particle*        particles;
	int              particleCount, particleCap;
} ParticleSystem;

#define PARTICLEFX_MAX_SYSTEMS 4

typedef struct ParticleFX {
	SceneObject          obj;
	const LvlParticleFX* data;
	ParticleSystem       systems[PARTICLEFX_MAX_SYSTEMS];
	float                timeAlive[PARTICLEFX_MAX_SYSTEMS];
	int                  systemCount;
	bool                 canAutoScroll;
	// Link: it follows the object it's linked to (by how far that one moves)
	SceneObject*         link;
	int                  linkType;
	Vec3                 linkAttachmentOffset, linkPrevious;
} ParticleFX;

void particleFXInit(ParticleFX* p, const LvlParticleFX* data, const LvlObject* obj, const ParticleLibrary* lib, Scene* s);
void particleFXFree(ParticleFX* p);
// The HorizontalFlipped setter (its systems follow).
void particleFXSetFlipped(ParticleFX* p, bool flipped);
void particleFXStopEmitters(ParticleFX* p);
void particleFXSetScene(ParticleFX* p, Scene* s); // (a pooled one spawned into another room's scene)
void particleFXStartEmitters(ParticleFX* p);
// A ParticleFX of one system that another object owns, ticks and draws (a projectile's trail): not in the scene,
// no time limit, finishing when stopped.
void particleFXInitOwned(ParticleFX* p, int project, const ParticleLibrary* lib, Scene* s);
void particleFXOwnedReset(ParticleFX* p, Vec3 pos); // ParticleFX.Reset at a position
void particleFXOwnedTick(ParticleFX* p, float dt);   // ParticleFX.Tick
void particleFXSetPosition(ParticleFX* p, Vec3 pos); // the Position setter (its systems follow)
void particleFXSetAngleOffset(ParticleFX* p, AnglePair a);
// GameObject2d.Link's setter (NULL unlinks), with its link type and offset set before.
void particleFXSetLink(ParticleFX* p, SceneObject* parent);

// A particle as drawn: its animation frame at a screen position (x, y - z), sorted by its Y.
bool particleVisible(const Particle* pt);
Vec3 particlePosition(const ParticleSystem* sys, const Particle* pt);
// Its render priority's layer name ("" for the default layer).
const char* particlePriority(const Particle* pt);
