// Animation set data (.anm, see include/anim_format.h) and the animator that plays it. Pure C with no 3DS
// dependencies, so game logic using it can be built and tested on the PC; drawing lives in anim.h.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "anim_format.h"

typedef struct {
	void*                 blob;     // whole .anm file; the pointers below point into it
	const TanmHeader*     hdr;
	const uint32_t*       sheetNames;
	const uint8_t*        palettes; // the palettes (anim_format.h's paletteGroups), or NULL for direct-color sets
	const uint8_t*        sheetGroups; // each sheet's palette group (TANM_DIRECT: direct color), or NULL
	const TanmFrameImage* frameImages;
	const TanmAnim*       anims;
	const TanmFrame*      frames;
	const TanmPiece*      pieces;
	const TanmBox*        boxes;
	const TanmAnchor*     anchors;
	const TanmMsg*        msgs;
	const char*           strings;
	void*                 sheets;   // anim.c: hdr->sheetCount C3D_Tex, ready to draw (NULL when data-only)
	int                   paletteRow;
	uint8_t*              sheetState; // views (animLoadSheets): each sheet 0 not loaded yet, 1 loaded, 2 failed
	uint32_t*             sheetUsed;  // views: each sheet's last use (animFrameStamp), or failed load
	uint8_t*              sheetTop;   // a set with palette rows, its sheets loaded: each sheet's highest palette index,
	                                  // the last of its row's colors its texels draw (255 until it's known)
	// Views of one set in several palette rows share one copy of its index sheets (each drawn through its own row:
	// animLoadSheetsShared)
	bool                  sharesSheets; // (another view owns the sheets)
	// animFind's table: the animations' indices by their lower case names' hash (open addressing, 0xFFFF empty), made
	// with the data and freed with it like the blob (a view shares its data's); NULL: searched in order
	uint16_t*             nameIndex;
	uint32_t              nameIndexMask;
	// Each animation's attack reach (its frames' attack boxes named "", their union: x, y, w, h; character.c's
	// animAttackReach), made with the data like nameIndex; NULL: a set without boxes, or worked out each time
	int32_t*              attackReach;
} AnimSet;

// Parses an .anm file already in memory; takes ownership of `blob` (freed by animDataFree).
bool        animDataParse(AnimSet* set, void* blob, size_t size);
void        animDataFree(AnimSet* set);
const AnimSet* animEmptySet(void); // (an animator with no animation data)
const char* animString(const AnimSet* set, uint32_t offset);
// Index of the animation with this name, ignoring case like the game; -1 if none.
int         animFind(const AnimSet* set, const char* name);

struct Animator;
// Receives a frame's event messages (such as "EndOfAntic") as the animator reaches the frame.
typedef void (*AnimEventFn)(void* ctx, const struct Animator* a, const char* event);

// The game's animator (AnimatedObject2d): each frame's duration counts down; at the last frame an
// animation either holds and pauses (CycleOnLastFrame) or reports finished for one update and then wraps.
// Like the game, a frame's events fire whenever the animator lands on it: switching animation,
// replaying, or advancing (not when the frame is set directly).
// (Its flags first, then what a tick reads, then what a frame change reads: a paused animator's tick reads only its
// first word, a playing one's its first 16 bytes, its drawing the first 28.)
typedef struct Animator {
	bool           finished;
	bool           paused;
	bool           cycleOnLastFrame;
	bool           justChangedFrame;
	bool           visible;          // Visible (Stop hides; playing shows)
	bool           reversed;         // _playReversed: playing from the last frame back (another animation clears it)
	bool           audioOff;         // !AudioMessageEnabled (a mutated player's own animator: its sounds not played)
	float          delay;            // time left on the current frame
	float          playSpeed;
	const AnimSet* set;
	int            anim;             // current animation index
	int            frame;            // frame within the animation
	AnimEventFn    onEvent;          // optional
	void*          eventCtx;
	const bool*    audible;          // its object's IsAudibleOnScreen (NULL: always, as an animator's own default)
} Animator;

// AudioManager.PlaySound for animations' sound messages (and the game's other sounds by name): set by the game
// (NULL: sounds aren't played, as in the tests).
extern void (*gPlaySoundHook)(const char* name);

// ContextManager.Loading as the game's frames see it: true while a stage fades in at its start, when animations' sound
// messages aren't played. Set by the game (false in the tests).
extern bool gContextLoading;

// The rest of AudioManager the game code reaches (cutscenes' sounds and music, bosses' music): set by the game
// (NULL: none, as in the tests).
typedef struct {
	int  (*find)(const char* name);          // GetSFXIDByName (-1: none)
	bool (*isLooped)(int id);                // GetSFX(id).IsLooped
	void (*play)(int id);
	void (*stop)(int id, bool immediate);
	bool (*isPlaying)(int id);               // IsSoundPlaying
	void (*playMusic)(const char* song, const char* intro, bool loop, bool allowResume, float volume);
	void (*stopMusic)(float fadeDuration);
	const char* (*currentMusic)(void);       // CurrentMusicName
} AudioHooks;
extern const AudioHooks* gAudioHooks;

// Starts on the set's first animation, as a freshly loaded animator does (no events fire). Clears the
// event hook; set onEvent/eventCtx afterwards.
void        animatorInit(Animator* a, const AnimSet* set);
// The game's CurrentAnimationID setter: switching animation restarts it; the same one is left alone;
// an invalid index (< 0) quietly selects animation 0 without restarting anything.
void        animatorSetAnim(Animator* a, int anim);
// The game's AnimatedGameObject.PlayAnimation: switches by name; replays if already playing it; keepFrame
// carries the frame and remaining delay over.
void        animatorPlay(Animator* a, const char* name, bool keepFrame, float speed);
void        animatorReplay(Animator* a);
// AnimatedObject2d.SetAnimationData: another set, at the same animation index (clamped), from its first frame (its
// messages sent)
void        animatorSetData(Animator* a, const AnimSet* set);
void        animatorStop(Animator* a);   // hidden and paused
void        animatorResume(Animator* a);
void        animatorReset(Animator* a);  // AnimatedObject2d.Reset: its animation restarts (no messages), normal speed
void        animatorSetFrame(Animator* a, int frame);
// AnimatedObject2d.PlayReversed: from here back to the first frame (the frame mirrored)
void        animatorPlayReversed(Animator* a);
void        animatorTick(Animator* a, float dt);
const char* animatorName(const Animator* a);
uint32_t    animatorFrame(const Animator* a); // absolute index into set->frames

// AnimatedObject2d.GetTimeUntilMessage for the current animation: the time from its start until the
// frame carrying an event message; -1 if none.
float       animTimeUntilMessage(const Animator* a, const char* message);
// The same for a set's animation (GetTimeUntilMessage(animID, ...)): -1 if none, or no such animation.
float       animTimeUntilMessageIn(const AnimSet* set, int anim, const char* message);
// The current animation's total duration (CurrentAnimationDuration).
float       animCurrentDuration(const Animator* a);
// GetAnimationDuration(anim): an animation's whole duration (0: none); GetAnimationDuration(anim, lastFrame): its frames
// before lastFrame
float       animDurationOf(const Animator* a, int anim);
float       animDurationUntil(const Animator* a, int anim, int lastFrame);
// IndexOfMessage / LastIndexOfMessage: the first frame from startFrame (or the last one at or before it)
// carrying an event message; -1 if none.
int         animMessageIndex(const Animator* a, int anim, const char* message, int startFrame, bool backwards);
