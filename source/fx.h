// The game's FX (Paris.Engine.Effects.FX): a pooled animation (hit sparks, dust, impacts) that plays where it's
// spawned and goes away when it finishes (or after a time limit). Pure C with no 3DS dependencies.
#pragma once
#include <stdbool.h>

#include "animdata.h"
#include "scene.h"
#include "../include/level_format.h"

typedef struct FX {
	SceneObject  obj;
	const LvlFX* data;
	Animator     anim;
	bool         dead;
	float        timer, timeLimit;
	float        alpha;          // Animator.AnimColor's alpha (drawing only)
	// Link: it follows the object it's linked to (by how far that one moves).
	SceneObject* link;
	int          linkType;       // LinkType (1: a character's vehicle position, its ground point)
	Vec3         linkAttachmentOffset, linkPrevious;
	bool         dieOnAnimationFinish; // FX.DieOnAnimationFinish (from its data at reset; spawners may change it)
	bool         flat;           // (a board's back spark: AnimatorOrientation Flat, hidden, drawn by its rider's RenderFlat)
} FX;

void fxInit(FX* fx, const LvlFX* data, const LvlObject* obj, const AnimSet* set, Scene* s);

// The camera blocks' triggered fade (BasicAnimatedGameObject's and TextureGameObject's): an object whose triggered
// color differs from its own listens for a camera block starting (message 20) and ending (21), and its color fades
// to the triggered one and back. Only the alpha changes (the packer checks the colors are otherwise white).
typedef struct {
	float   duration; // _fadeDuration
	uint8_t state;    // _currentFadeState
	uint8_t own, triggered; // the alphas of its own color and of its triggered one
} TriggeredFade;

// BasicAnimatedGameObject: a stage decoration or cutscene puppet playing its animation in place. The stage draws
// it; this keeps its animation running in the scene for its animation events (SpawnFX) and random start frame.
typedef struct BasicAnim {
	SceneObject         obj;
	const LvlBasicAnim* data;
	Scene*              scene;
	Animator            anim;
	float               alpha;  // Animator.AnimColor's alpha (cutscene and triggered fades; drawing only)
	float               scale;  // Animator.Scale (a cutscene's zoom; drawing only)
	TriggeredFade       fade;
	// CutsceneTenderizer (data->cutsceneTenderizer): it's been on screen, how long it's been off it since, its dust
	bool                hasAppeared;
	float               timeOutsideScreen;
	struct ParticleFX*  dust[3]; // (NULL until it's spawned them, and once they're stopped)
} BasicAnim;

void basicAnimInit(BasicAnim* b, const LvlBasicAnim* data, const LvlObject* obj, const AnimSet* set, Scene* s);
// The Active setter (CutsceneTenderizer's): switched off, its dust stops
void basicAnimOnSetActive(BasicAnim* b, bool active);

// TextureGameObject, one with a triggered fade: the stage draws its static image (linked by game.c), with its color.
typedef struct TextureObject {
	SceneObject       obj;
	const LvlTexture* data;
	float             alpha; // CurrentColor's alpha (drawing only)
	TriggeredFade     fade;
} TextureObject;

void textureObjectInit(TextureObject* t, const LvlTexture* data, const LvlObject* obj, Scene* s);

// GameObjectPoolManager.SpawnObject(path, pos) for an FX pool: NULL if there's no such pool or it's used up.
FX* fxSpawn(Scene* s, const char* path, Vec3 pos);
// FX.Stop: done (gone, unless persistent)
void fxStopFX(FX* fx);
// AnimatedGameObject.PlayAnimation and Animator.CurrentAnimationName (switching without replaying).
void fxPlay(FX* fx, const char* anim);
void fxSetAnimation(FX* fx, const char* anim);
// GameObject2d.Link's setter (NULL unlinks).
void fxSetLink(FX* fx, SceneObject* parent);
// GameObject2d.GetChildPosition: where the linked parent holds it.
Vec3 fxChildPosition(const FX* fx);
// GameObject2d.GetChildAttachmentPoint: the parent's position (a character's: its vehicle's, on the ground, for
// link type 1)
Vec3 sceneChildAttachmentPoint(const SceneObject* parent, int linkType);

// The scene's pool for a path (GameObjectPoolManager's key), or -1.
int scenePoolIndex(const Scene* s, const char* path);
// GameObjectPoolManager.SpawnObject(path, pos) for any pool: the spawned object, or NULL.
SceneObject* sceneSpawnByPath(Scene* s, const char* path, Vec3 pos);
// HorizontalFlipped's setter for a spawned object (a ParticleFX's systems follow).
void sceneSetObjectFlipped(SceneObject* o, bool flipped);
// GameAnimationMessageHandler.HandleMessage: a "SpawnFX:" animation event spawns its FX at the animator's anchor
// (from spawnPos, the object's GetSpawnFXPosition); NULL for other events.
// The randomized effects' shuffled orders (GameInfo._randomizedFXSequences, kept as long as the game runs) forgotten: a
// co-op game's start, so that what either 3DS played before it doesn't reach its random draws
void fxForgetRandomized(void);

SceneObject* fxSpawnFromMessage(Scene* s, const char* message, Vec3 spawnPos, const Animator* animator, bool animatorFlipped,
                                bool parentFlipped);
// AttackResultEx.SpawnHitFX
void attackResultSpawnHitFX(Scene* s, const AttackResult* r);
// GameInfo.SelectRandomizedFX: the next path from a randomized list (a shuffled order, refilled when empty).
const char* sceneSelectRandomizedFX(Scene* s, const LvlPathList* list);
