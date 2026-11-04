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
	SceneObject*         deflector;       // Deflector: whoever sent it back (credited with its hits on enemies)
	SceneObject*         ignore;         // Projectile.Spawn's objectsToIgnore (the thrower's slam victim), or NULL
	Vec3                 throwDirection;
	bool                 verticalFlipped;
	float                timeAlive, offscreenTimer, deathTimer, armingDelayTimer, preActiveTimer;
	float                overrideTimeLimit; // OverrideTimeLimit (< 0: none, its own TimeLimit)
	Vec3                 dirtyRef;    // where it was at the last visibility pass (GameObject2d.Dirty: it moved since)
	bool                 hasDirtyRef;
	bool                 deathComplete, isDeathByGroundHit, wasDeflected, playedPreActive, hasPlayedPostDeathSound;
	int                  bounceCounter, bounceTotal;
	// Its shadow's animation (ShadowOverrideAnimation's index in its set; -1: its own current one)
	int                  shadowOverrideAnim;
	// Throwable
	SceneObject*         trigger;
	SceneObject*         deathFX, *postDeathFX; // the death particle effects it waits for
	bool                 warningMarkerVisible;
	// (drawing only) its warning marker (HUD\Warning's Groundmarker): where it was when it warned, how high above the
	// ground it was placed (Reset's _markerOffset), and the marker's animator (projectileSetWarningSet's set; ticked while
	// it shows, never restarted)
	Vec3                 markerPos;
	float                markerOffsetY;
	Animator             marker;
	// SplinterSuperFlyingKick, Boomerang: where it was thrown from (InitialPosition)
	Vec3                 throwStart;
	// Boomerang: how far it flies before turning back (its thrower's range), and its way back
	float                range;
	bool                 isComingBack, wasDestroyed;
	// Its trail (TrailParticleSystemPath): particles it ticks and draws, following it
	ParticleFX           trail;
	bool                 hasTrail, trailStarted;
	Vec3                 trailLinkPrevious;
	// SplinterSuperFlyingKick's motion trail (drawing only): MotionTrail(3, 0.05, 1) as the player's, in its
	// IndexedTintedFlashMotionTrailFilter's color (its thrower's special trail color)
	struct {
		bool     visible;
		float    x, y;                    // where the animator drew it (screen space: y less height)
		uint32_t frame;
		bool     flipped;
	} motionTrailItems[3];                // MotionTrail.Items, oldest first (a circular list of 3)
	int                  motionTrailItemCount, motionTrailItemFirst;
	float                motionTrailIntervalTimer;
	uint8_t              motionTrailColor[4];
	// MetalheadMissile: where it comes down (and its target marker), from how high
	bool                 mhHasTarget, mhHasStartedFalling, mhWasKilled;
	float                mhScreenEdgeHeight, mhTarget[2];
	struct FX*           mhTargetFX;
	// ChromeDomeMissile (the same target fields): at a player, or somewhere in an area clear of everyone
	bool                 cdShouldTargetPlayer;
	bool                 neverOffscreenDestroyed; // (MinimumOffScreenTimeBeforeDestroying set to float.MaxValue: Slash's stalactites)
	Rect                 cdTargetArea;
} Projectile;

// Projectile classes (LvlProjectile.projClass)
enum { PROJ_CLASS_BASE, PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK, PROJ_CLASS_KARAI_SUPER_FLYING_KICK,
        PROJ_CLASS_KARAI_SPECIAL_ATTACK, PROJ_CLASS_BOOMERANG, PROJ_CLASS_RAHZAR_BURP, PROJ_CLASS_METALHEAD_MISSILE,
        PROJ_CLASS_CHROME_DOME_MISSILE };
// The classes that are IFreezable (the specials' projectiles; not the Boomerang)
static inline bool projectileClassIsFreezable(int projClass)
{
	return projClass == PROJ_CLASS_SPLINTER_SUPER_FLYING_KICK || projClass == PROJ_CLASS_KARAI_SUPER_FLYING_KICK ||
	       projClass == PROJ_CLASS_KARAI_SPECIAL_ATTACK;
}

void projectileInit(Projectile* p, const LvlProjectile* data, const LvlObject* obj, const AnimSet* set,
                    const AttackList* attacks, const ParticleLibrary* particles, Scene* s);
void projectileFree(Projectile* p);
// The HUD's warning set (HUD\Warning): the Throwables' warning markers (NULL, as in the tests: none)
void projectileSetWarningSet(const AnimSet* set);

// Projectile.Throw (Throwable's: its triggered attack, if any, replaces the one given; then it flies).
void projectileThrow(Projectile* p, Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 acceleration, Vec3 speed,
                     Vec3 maxSpeed);
// Throwable.PickUp / Drop
void throwablePickUp(Projectile* p, Scene* s, SceneObject* owner);
void throwableDrop(Projectile* p, Scene* s);
// Projectile.Spawn: a projectile from the attack's pool, thrown from pos along dir (scaled by the attack's
// speeds; NULL if the attack has none or its pool is used up).
Projectile* projectileSpawn(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 dir);
// The duration of one of its animations by name (0: none)
float projectileAnimDuration(const Projectile* p, const char* name);
// Animator.CurrentAnimationName's setter on it (a set animation: SuperShredder's shadow counter's clones)
void projectileSetAnim(Projectile* p, const char* name);
// Projectile.Spawn with its acceleration and speeds given (not from the attack)
Projectile* projectileSpawnEx(Scene* s, SceneObject* owner, const AttackStats* attack, Vec3 pos, Vec3 accel, Vec3 speed,
                              Vec3 maxSpeed);
// Projectile.GetAttackBoxDefaultType: who it can hit (COL_* flags)
uint16_t projectileAttackBoxType(const Character* c);
// Projectile.CanBeDeflected: a deflectable one still flying its first way
bool projectileCanBeDeflected(const Projectile* p);
// Projectile.Deflect: sent back the way it came (or broken, if it dies on a deflect)
void projectileDeflect(Projectile* p, Scene* s, SceneObject* instigator);
// Projectile.GetVulnerabilityBox: its animation's vulnerability (or attack) box, else its body
Rect projectileVulnBox(const Projectile* p, int index);
// PlayAnimation (Karai's special projectiles each play one of their animations)
void projectilePlay(Projectile* p, const char* name);
// ICameraBlockWaveObject.IsBlockingWaveCompletion
bool projectileIsBlockingWave(const Projectile* p);
void projectileKillOrDespawn(Projectile* p, Scene* s, bool kill);
// Throwable as an ITrigger3DListener (and for the wave messages 32/33): OnTriggerSetup waits for the trigger;
// OnTriggered sets it off (after its activation delay).
void throwableOnTriggerSetup(Projectile* p, Scene* s);
void throwableOnTriggered(Projectile* p, Scene* s, SceneObject* trigger);
