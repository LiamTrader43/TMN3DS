// The game's Hazard, Boulder and Manhole: a stage danger with a body that hurts whoever comes within its radius (and its
// animation's attack boxes): on the second stage, the parked cars that roll out across the street. A Character
// underneath supplies the body, animator and boxes. Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "character.h"
#include "trigger.h"
#include "../include/level_format.h"

// Hazard's FSM, then Boulder's
enum {
	HAZARD_WAITING_FOR_TRIGGER, HAZARD_IDLE, HAZARD_DEAD, HAZARD_SPIN_ON, HAZARD_SPIN_OFF, HAZARD_OFF, HAZARD_SURVIVAL_HIDDEN,
	BOULDER_WAITING_TO_SPAWN,
};

#define HAZARD_MAX_RECENT_VICTIMS 8

struct ParticleFX;
typedef struct Hazard {
	Character          c;            // must stay first
	// (What every frame reads of a hazard's own part, a far-off idle one's too (its tick, post-tick, visibility and the
	// drawing's list), together in the cache lines after the character's: on the Old 3DS each line a pass reads of each
	// of Stage 15's ~100 rows is a miss, most of their cost. The level data's fields among them are copied here at its
	// init, being far apart in it and never changing. Its tick reads the first two lines, its visibility the first and
	// third, its collision its still collision's.)
	const LvlHazard*   data;
	int                recentCount;
	float              timeAlive, hitTargetDeathDelayTimer;
	bool               hasOverlay, hasEmbers;
	bool               warningWaitingForSetup; // _warningWaitingForSetup
	bool               isExpandable, isBoulder, isManhole, isLavaPit; // (data's)
	bool               noAttackBoxes; // (its set's frames have none: never one of the attack box pass's attackers)
	float              attackRadius, timeLimit, onTimer; // (data's)
	// WarningIcon (an autoscroll stage's: at the screen's edge on its side once it's close to the middle; its set read
	// each frame)
	Animator           warning;
	Rect               selectionBox;  // ExpandableHazard: its row's frame, as of its reset (its visibility zone)
	float              offTimer;                  // (data's)
	int                expandSize, expandSpacing; // (data's)
	StillCollision     still CACHE_ALIGNED; // (Character.still; on its own cache lines)
	CharClass          cls;
	const AttackStats* attack;
	float              deathTimer;
	bool               offDidInitialDelay, trigger;
	struct {
		SceneObject* victim;
		float        gracePeriodTimer;
	} recent[HAZARD_MAX_RECENT_VICTIMS]; // _recentExplosionVictimsInfo (recentCount of them)
	float              moveDir[2];    // Boulder: MovementDir, normalized
	struct ParticleFX* activeFX;      // _activeFX: its particles while it's active (ActiveFXPath)
	bool               isOpen;        // Manhole: _isOpen (its wave not yet started: closed)
	bool               isAutoScrollLevel; // _isAutoScollLevel
	Trigger3D          selfTrigger;   // SelfTriggerHazard: the trigger it makes for itself (_trigger)
	// LavaPit: its cover (the overlay, its shards' anchors) and embers (hasOverlay, hasEmbers), where they were last
	// placed (PostTick; only a lava pit's is read)
	Animator           overlay, embers;
	Vec3               overlayPos;
	// Manhole._bubbleMessages: the fallen players' lines, each waiting FallInHoleMessageDelay
	struct {
		float delayTimer;
		char  locId[64];
	} bubbleMessages[SCENE_MAX_PLAYERS];
	int                bubbleMessageCount;
} Hazard;

// The warning icon's animation set (HUD\Warning\Warning)
void hazardSetWarningSet(const AnimSet* set);

void hazardInit(Hazard* h, const LvlHazard* data, const LvlObject* obj, const AnimSet* set, const AttackList* attacks,
                Scene* s);
// A LavaPit's cover and embers (their own sets)
void hazardInitLavaPit(Hazard* h, const AnimSet* overlay, const AnimSet* embers);
// LavaPit.IsOpen, Open (a Stone Warrior leaping out of it)
bool hazardLavaPitIsOpen(const Hazard* h);
void hazardLavaPitOpen(Hazard* h, Scene* s);
// ITrigger3DListener: a trigger it's the target of sets it waiting (OnTriggerSetup) and sets it off (OnTriggered).
void hazardOnTriggerSetup(Hazard* h, Scene* s);
void hazardOnTriggered(Hazard* h, Scene* s);
// Billboard.CanFall (a billboard still up) and Fall
bool hazardBillboardCanFall(const Hazard* h);
void hazardBillboardFall(Hazard* h, Scene* s);
// Hazard.OnAttackOutcome (its attack boxes' hits)
void hazardOnAttackOutcome(Character* c, Scene* s, const AttackResult* r);
// GetAttackBoxDefaultType: by its targets
uint16_t hazardAttackBoxType(const Character* c);
// Manhole.IsPositionClose: within its reach's radius (the player's climb-out spots avoid these)
bool hazardIsNearManhole(const Hazard* h, float x, float y);

// Hazard.SurvivalEnabledOutsideArena
bool hazardSurvivalEnabledOutsideArena(const struct Hazard* h);
