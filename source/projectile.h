// The game's Projectile and Throwable (a thrown or falling object: a carried PC monitor, crate or camera,
// or a studio light dropping on a wave). A Character underneath supplies the body, the animator and the
// attack boxes; the object itself is no character (it can't be hit). Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "character.h"
#include "particles.h"
#include "../include/level_format.h"

// Projectile's FSM, then Throwable's
enum {
	PROJ_IDLE, PROJ_DEAD,
	THROWABLE_PICKED_UP, THROWABLE_DROPPED, THROWABLE_LANDED, THROWABLE_WARNING, THROWABLE_WAITING_FOR_ACTIVATION_DELAY,
	THROWABLE_WAITING_FOR_TRIGGER,
};

typedef struct Projectile {
	Character            c;               // must stay first
	CharClass            cls;
	const LvlProjectile* data;
	const AttackStats*   triggeredAttack; // Throwable.TriggeredAttack
	const AttackStats*   currentAttack;   // _currentAttack (the damage is c.currentAttackDamage)
	SceneObject*         owner;
	SceneObject*         ignore;          // Projectile.Spawn's objectsToIgnore (the thrower's slam victim), or NULL
	Vec3                 throwDirection;
	bool                 verticalFlipped;
	float                timeAlive, offscreenTimer, deathTimer, armingDelayTimer, preActiveTimer;
	bool                 deathComplete, isDeathByGroundHit, wasDeflected, playedPreActive, hasPlayedPostDeathSound;
	int                  bounceCounter, bounceTotal;
	// Throwable
	SceneObject*         trigger;
	SceneObject*         deathFX, *postDeathFX; // the death particle effects it waits for
	bool                 warningMarkerVisible;
	// SplinterSuperFlyingKick: where it was thrown from (InitialPosition)
	Vec3                 throwStart;
	// Its trail (TrailParticleSystemPath): particles it ticks and draws, following it
	ParticleFX           trail;
	bool                 hasTrail, trailStarted;
	Vec3                 trailLinkPrevious;
} Projectile;

// Projectile classes (LvlProjectile.projClass)
enum { PROJ_CLASS_BASE, PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK, PROJ_CLASS_KARAI_SUPER_FLYING_KICK,
        PROJ_CLASS_KARAI_SPECIAL_ATTACK };

void projectileInit(Projectile* p, const LvlProjectile* data, const LvlObject* obj, const AnimSet* set,
                    const AttackList* attacks, const ParticleLibrary* particles, Scene* s);
void projectileFree(Projectile* p);

// Projectile.Throw (Throwable's: its triggered attack, if any, replaces the one given; then it flies).
void projectileThrow(Projectile* p, Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 acceleration, Vec3 speed,
                     Vec3 maxSpeed);
// Throwable.PickUp / Drop
void throwablePickUp(Projectile* p, Scene* s, SceneObject* owner);
void throwableDrop(Projectile* p, Scene* s);
// Projectile.Spawn: a projectile from the attack's pool, thrown from pos along dir (scaled by the attack's
// speeds; NULL if the attack has none or its pool is used up).
Projectile* projectileSpawn(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 dir);
// PlayAnimation (Karai's special projectiles each play one of their animations)
void projectilePlay(Projectile* p, const char* name);
// ICameraBlockWaveObject.IsBlockingWaveCompletion
bool projectileIsBlockingWave(const Projectile* p);
void projectileKillOrDespawn(Projectile* p, Scene* s, bool kill);
// Throwable as an ITrigger3DListener (and for the wave messages 32/33): OnTriggerSetup waits for the trigger;
// OnTriggered sets it off (after its activation delay).
void throwableOnTriggerSetup(Projectile* p, Scene* s);
void throwableOnTriggered(Projectile* p, Scene* s, SceneObject* trigger);
