// Combat data shared by players and enemies: the game's attack list (AttackStats and its Melee/Enemy/Player/
// Projectile subclasses), the damage an attack deals (DamageInfoEx) and what a hit did (AttackResultEx).
// Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gametypes.h"
#include "physics.h"
#include "../include/level_format.h"

// DamageType
enum {
	DAMAGE_NORMAL, DAMAGE_BURN, DAMAGE_FREEZE, DAMAGE_ELECTRIC, DAMAGE_SQUISHED, DAMAGE_SPINNING, DAMAGE_HOLE,
	DAMAGE_RAT_KING_GRAB, DAMAGE_DIZZY, DAMAGE_SLIP, DAMAGE_POKE_TRIGGER, DAMAGE_POKE_DAMAGE, DAMAGE_STOMACH,
	DAMAGE_NO_KO, DAMAGE_NO_KO_GRAB_ANTIC, DAMAGE_PARADOX_CRYSTAL_FREEZE,
};

// DamageFlag
enum {
	DAMAGE_FLAG_ALWAYS_HURT = 1,
	DAMAGE_FLAG_CUSTOM_HURT = 2,
	DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE = 4,
};

// HitDirectionReaction
enum {
	HIT_DIR_FACING, HIT_DIR_INV_FACING, HIT_DIR_RELATIVE_TO_PIVOT, HIT_DIR_DISPLACEMENT, HIT_DIR_VICTIM_BACKWARDS,
	HIT_DIR_ALWAYS_LEFT, HIT_DIR_ALWAYS_RIGHT,
};

// AttackerEffectType
enum { ATTACKER_EFFECT_NONE, ATTACKER_EFFECT_ARMOR, ATTACKER_EFFECT_ARMOR_NO_KO, ATTACKER_EFFECT_INVINCIBLE };

// The attack's class in the game's attack list.
enum { ATTACK_CLASS_BASE, ATTACK_CLASS_MELEE, ATTACK_CLASS_ENEMY, ATTACK_CLASS_PLAYER, ATTACK_CLASS_PROJECTILE };

// One entry of the game's attack list, with every field of every class (unused ones zero): the level
// file's record (include/level_format.h). Attack references are indices, -1 for none.
typedef LvlAttack AttackStats;

static inline bool attackIsArmor(const AttackStats* a)
{
	return a->attackerEffect == ATTACKER_EFFECT_ARMOR || a->attackerEffect == ATTACKER_EFFECT_ARMOR_NO_KO;
}
static inline bool attackIsInvincible(const AttackStats* a) { return a->attackerEffect == ATTACKER_EFFECT_INVINCIBLE; }
static inline bool attackIsMelee(const AttackStats* a) { return a->cls != ATTACK_CLASS_BASE && a->cls != ATTACK_CLASS_PROJECTILE; }

typedef struct {
	const AttackStats* attacks;
	int                count;
} AttackList;

const AttackStats* attackFind(const AttackList* list, const char* name);
const AttackStats* attackAt(const AttackList* list, int index); // NULL for -1 (none)

struct SceneObject;

// DamageInfo.MULTIHIT_ATTACKID
#define ATTACK_ID_MULTIHIT INT32_MIN

// DamageInfoEx: what an attack deals. Characters own theirs; hit results keep copies (the fields a victim
// reads are fixed once set up).
typedef struct {
	bool                valid;          // the game's reference is non-null
	float               damage;
	bool                hasDamagePlayer, hasDamageMutationFallback;
	float               damagePlayer, damageMutationFallback;
	struct SceneObject* owner;
	int32_t             attackId;
	uint16_t            damageProperties;
	float               hurtDuration;
	Impulse             pushbackImpulse;
	float               freezeDuration;
	int32_t             multiHitCount;
	float               multiHitDelay;
	bool                multiHitBossOnly;
	Range               depth;
	const AttackStats*  attack;
	uint8_t             damageType;
	bool                canInitiateGrab, isShieldBreaker, isKnockdown, isKnockdownThrown;
	Impulse             knockdownHorizontalImpulse, knockdownVerticalImpulse;
	float               knockdownGroundBounceFactor;
	Impulse             knockdownGroundHorizontalBounceOverride, knockdownGroundVerticalBounceOverride;
	float               knockdownVerticalRepositionHeight;
	bool                hasHit, canBeBlocked;
	float               dizzyDuration;
	bool                faceInstigatorOnHit;
} DamageInfo;

static inline bool damageMultiHitInfinite(const DamageInfo* d) { return d->attackId == ATTACK_ID_MULTIHIT; }

// AttackStats.GenerateDamageInfo: a new damage info (with a new attack id) owned by `owner`.
DamageInfo damageInfoGenerate(const AttackStats* attack, struct SceneObject* owner);
// DamageInfo.RefreshAttack / Reset.
void damageInfoRefresh(DamageInfo* d, bool forceNewAttackId);
void damageInfoReset(DamageInfo* d);

// AttackResult types (AttackResultType and AttackResultTypeEx)
enum {
	RESULT_HURT, RESULT_UNAFFECTED, RESULT_KNOCKDOWN, RESULT_JUGGLE, RESULT_ARMORED, RESULT_BLOCKED, RESULT_FALL_IN_HOLE,
	RESULT_DIZZY, RESULT_SLIPPED, RESULT_POKE_TRIGGERED, RESULT_POKE_HURT, RESULT_FROZEN, RESULT_BURNT,
	RESULT_ELECTROCUTED, RESULT_SQUISHED, RESULT_PARADOX_CRYSTAL_FROZEN,
};

// AttackResultEx. `valid` is false for the game's null.
typedef struct {
	bool                valid;
	int                 result;          // RESULT_*
	bool                wasOnGround, victimHasJustDied, isInstantaneous;
	struct SceneObject* victim;
	DamageInfo          damage;          // DamageInfo (damage.valid false for null)
	Vec3                normal;
	Rect                overlap;
} AttackResult;

static inline struct SceneObject* attackResultInstigator(const AttackResult* r)
{
	return r->damage.valid ? r->damage.owner : NULL;
}
// ParisMath.AngleBetween (signed, -pi..pi)
float parisAngleBetween(float ax, float ay, float bx, float by);

// AttackResultEx.DidDamage
bool attackResultDidDamage(const AttackResult* r);

// EllipseCollisionManager.Collide: whether two axis-aligned ellipses (centers, radii) overlap.
bool ellipseCollide(double x0, double y0, double w0, double h0, double x1, double y1, double w1, double h1);
