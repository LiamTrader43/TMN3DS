#include "playlog.h"

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "crash.h"

#ifdef PERF_LOG

#define PLAYLOG_PATH  "sdmc:/3ds/TMN3DS/playtest.log"
#define PLAYLOG_KEEP  (48 * 1024) // (written out before it's full)
#define SLOW_FRAME_MS 18.0f       // (a frame that missed its vsync: 16.7 ms, a margin for timing jitter)
#define BUDGET_MS     16.6f

static char     gBuf[PLAYLOG_KEEP + 512];
static size_t   gLen;
static char     gContext[64] = "menu";
static unsigned gFrame;
static bool     gSkipNext; // (the frame after a write)

static void append(const char* fmt, va_list ap)
{
	if (gLen >= PLAYLOG_KEEP)
		playlogFlush();
	int n = vsnprintf(gBuf + gLen, sizeof(gBuf) - gLen, fmt, ap);
	if (n > 0)
		gLen += (size_t)n < sizeof(gBuf) - gLen ? (size_t)n : sizeof(gBuf) - gLen - 1;
}

static void entry(const char* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	append(fmt, ap);
	va_end(ap);
}

void playlogSetContext(const char* context)
{
	snprintf(gContext, sizeof(gContext), "%s", context);
	crashSetWhere(context);
}

void playlogNewStage(void)
{
	gFrame = 0;
	crashNewStage();
	gSkipNext = true;
}

void playlogFrame(float tickMs, float cpuMs, float gpuMs, float frameMs, const char* state, float x, float y)
{
	gFrame++;
	crashFrame();
	if (gSkipNext) {
		gSkipNext = false;
		return;
	}
	if (frameMs > SLOW_FRAME_MS || tickMs + cpuMs > BUDGET_MS || gpuMs > BUDGET_MS)
		entry("SLOW\t%s\tframe %u\t%s\tframe %.1f ms\tupdate %.1f\tcpu %.1f\tgpu %.1f\tat %.0f,%.0f\n", gContext, gFrame,
		      state, frameMs, tickMs, cpuMs, gpuMs, x, y);
}

void playlogLateLoad(const char* sheet) { entry("LATE\t%s\tframe %u\t%s\n", gContext, gFrame, sheet); }

void playlogNote(const char* fmt, ...)
{
	entry("NOTE\t%s\tframe %u\t", gContext, gFrame);
	va_list ap;
	va_start(ap, fmt);
	append(fmt, ap);
	va_end(ap);
	entry("\n");
}

void playlogFlush(void)
{
	if (!gLen)
		return;
	FILE* f = fopen(PLAYLOG_PATH, "a");
	if (f) {
		fwrite(gBuf, 1, gLen, f);
		fclose(f);
	}
	gLen = 0;
	gSkipNext = true;
}

void playlogCrash(const char* line)
{
	Handle f;
	if (R_FAILED(FSUSER_OpenFileDirectly(&f, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
	                                     fsMakePath(PATH_ASCII, PLAYLOG_PATH + 5), FS_OPEN_WRITE | FS_OPEN_CREATE, 0)))
		return;
	u64 size = 0;
	FSFILE_GetSize(f, &size);
	u32 done = 0, n = (u32)strlen(line);
	if (gLen)
		FSFILE_Write(f, &done, size, gBuf, (u32)gLen, 0);
	FSFILE_Write(f, &done, size + gLen, line, n, FS_WRITE_FLUSH);
	FSFILE_Close(f);
	gLen = 0;
}

#else

// (where in the game and its frames: still kept, for a crash's report)
void playlogSetContext(const char* context) { crashSetWhere(context); }
void playlogNewStage(void) { crashNewStage(); }
void playlogFrame(float tickMs, float cpuMs, float gpuMs, float frameMs, const char* state, float x, float y)
{
	(void)tickMs, (void)cpuMs, (void)gpuMs, (void)frameMs, (void)state, (void)x, (void)y;
	crashFrame();
}
void playlogLateLoad(const char* sheet) { (void)sheet; }
void playlogNote(const char* fmt, ...) { (void)fmt; }
void playlogFlush(void) {}
void playlogCrash(const char* line) { (void)line; }

#endif
