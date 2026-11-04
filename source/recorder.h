// The recorder build's input log (make RECORDER=1: the debug menu's Record and Play the recording, for filming the
// game without a tripod). From a stage's load on, every frame the game ticks has its buttons and circle pad kept, with
// what else reaches the game's logic between its frames while it's halted (the pause menu's: the sounds' clock ticking
// on, the random generator's draws, the camera shake option), and every few frames a fingerprint of the game's state.
// Loaded again as it started and fed the same frames, the stage plays the same, frame by frame (the game's logic runs
// at a fixed step and reads nothing else); the fingerprints tell if it doesn't.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "random.h"

// A frame's input: hidKeysHeld/Down and the circle pad (readStick's)
typedef struct {
	uint32_t held, down;
	float    sx, sy;
} RecInput;

// What happened before a frame, the game halted (only what changed)
typedef struct {
	uint32_t frame;     // (the frame it comes before)
	uint16_t idleTicks; // (the sounds' clock: audioTick's while halted)
	int8_t   shake;     // (gDisableCameraShake's new value; -1: unchanged)
	int32_t  rng;       // (the random generator's new state: its index in rngs; -1: unchanged)
} RecEvent;

#define REC_PRINT_EVERY 30 // (a fingerprint after every 30th frame)

typedef struct {
	void*     start;     // (what the stage's load started from: the game's, startSize bytes)
	size_t    startSize;
	RecInput* runs;      // (the frames' inputs, a run of the same one's frames in runFrames)
	uint32_t* runFrames;
	int       runCount, runCap;
	uint32_t  frames;    // (the frames logged)
	RecEvent* events;
	int       eventCount, eventCap;
	Random*   rngs;
	int       rngCount, rngCap;
	uint32_t* prints;    // (prints[i]: after frame (i + 1) * REC_PRINT_EVERY - 1)
	int       printCount, printCap;
	bool      full;      // (out of memory: the log stopped there, unusable)
} RecLog;

// A new log (the old one's freed): its start's room, zeroed (NULL if there's no memory)
void* recLogReset(RecLog* l, size_t startSize);
void recLogFree(RecLog* l);
// A copy of a whole log (false: no memory, dst empty)
bool recLogCopy(RecLog* dst, const RecLog* src);
// Before the next frame: its event (rng NULL: unchanged)
void recLogAddEvent(RecLog* l, int idleTicks, int shake, const Random* rng);
void recLogAddFrame(RecLog* l, const RecInput* in);
void recLogAddPrint(RecLog* l, uint32_t print);
// The memory the log holds
size_t recLogBytes(const RecLog* l);

// Reading a log from its first frame
typedef struct {
	const RecLog* l;
	uint32_t      frame;  // (the next frame's index)
	int           run, inRun, event;
} RecCursor;

void recCursorStart(RecCursor* c, const RecLog* l);
// The next frame's event (NULL: none) and input; false once the log's frames are all read
bool recCursorNext(RecCursor* c, const RecEvent** ev, RecInput* in);
