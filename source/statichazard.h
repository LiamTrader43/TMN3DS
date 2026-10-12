// The game's StaticHazard and Thrower: an animated stage object (no body) that attacks every so often while it's on
// screen; a Thrower (the fourth stage's monkeys) throws its projectile at the nearest character within its zone,
// timed to land on them. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "character.h"
#include "scene.h"
#include "../include/level_format.h"

// StaticHazard's FSM
enum { STATIC_HAZARD_WAITING_FOR_TRIGGER, STATIC_HAZARD_IDLE, STATIC_HAZARD_PRE_ATTACK, STATIC_HAZARD_ATTACK,
       STATIC_HAZARD_POST_ATTACK };

typedef struct StaticHazard {
	SceneObject            obj;
	const LvlStaticHazard* data;
	Scene*                 scene;
	Animator               anim;
	Animator               overlay;       // _overlayAnimator (drawn just under it)
	bool                   overlayFlipped; // ...its facing, which only its drawing sets (unflipped until then)
	const AttackStats*     attack;
	uint8_t                state;
	bool                   stateChanged;
	float                  timer;
	struct Character*      target;        // Thrower._target
	DamageInfo             damage;        // _currentDamageInfo (AlwaysHurt)
	struct Character*      damaged[8];    // Laser._damagedCharacters
	uint8_t                damagedCount;
} StaticHazard;

void staticHazardInit(StaticHazard* h, const LvlStaticHazard* data, const LvlObject* obj, const AnimSet* set,
                      const AttackList* attacks, Scene* s);

// BaxterLaser: a cannon by Baxter's capsule (a StaticHazard with a body: its beam is its animation's attack boxes).
// Hidden off to its side, it slides in when shown, fires once told to, and slides back out when hidden.
enum { BAXTER_LASER_HIDDEN = 5, BAXTER_LASER_MOVE_TO_SHOW, BAXTER_LASER_MOVE_TO_HIDE };

typedef struct BaxterLaser {
	Character              c; // must stay first
	CharClass              cls;
	const LvlStaticHazard* data;
	Animator               overlay;
	float                  timer, moveToShowAccumulatedTime, hiddenPositionX;
	bool                   canFire;
} BaxterLaser;

void baxterLaserInit(BaxterLaser* l, const LvlStaticHazard* data, const LvlObject* obj, const AnimSet* set, Scene* s);
void baxterLaserHide(BaxterLaser* l);
void baxterLaserShow(BaxterLaser* l);
static inline void baxterLaserFire(BaxterLaser* l) { l->canFire = true; }
static inline bool baxterLaserHasFired(const BaxterLaser* l) { return l->c.state == STATIC_HAZARD_IDLE; }
static inline bool baxterLaserIsHidden(const BaxterLaser* l) { return l->c.state == BAXTER_LASER_HIDDEN; }
// Easing.EaseIn(start, end, linearStep, EasingType.Sine)
float easeInSine(double start, double end, double p);
