// The playtest log (sdmc:/3ds/TMN3DS/playtest.log, appended to): the sheets a stage's preload missed (each late
// load) and the slow frames, each with where in the game it was. Kept in memory and written out at quiet moments (a
// stage's load and end, the pause menu, leaving the game), so writing it doesn't slow the frames it measures. Off
// (no file) in a build without PERF_LOG.
#pragma once
#include <stdbool.h>

// What's playing, put in front of each entry ("Stage_05 room 2"); a new stage's starts its frame count over
void playlogSetContext(const char* context);
void playlogNewStage(void);
// A frame's end: its update and drawing times (ms), the time since the last frame's end (ms), what it's doing (a
// short note: "play", "paused"...), the player's position. Logs it if it was slow.
void playlogFrame(float tickMs, float cpuMs, float gpuMs, float frameMs, const char* state, float x, float y);
// A sheet loaded after the stage's preload (its name and palette row)
void playlogLateLoad(const char* sheet);
// A line of its own (a stage's start or end, a note)
void playlogNote(const char* fmt, ...);
// Writes what's kept to the file (the frame after it doesn't count as slow: the write's own time)
void playlogFlush(void);
// A crash's (crash.c): what's kept, then that line, written straight to the file (no stdio, no malloc)
void playlogCrash(const char* line);
