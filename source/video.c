#include "video.h"
#include "crash.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "data.h"
#include "playlog.h"
#include "../include/video_format.h"

#define INTRO_VIDEO  "video/TMNT_GameIntro.etc"
#define INTRO_MUSIC  "TMNT_GameIntro"
#define TEX_W        512
#define TEX_H        256
#define SKIP_FADE    0.5f // (VideoContext.SKIP_FADE_OUT_DURATION)
#define START_FADE   0.3f // (ContextManager.DoneLoading's fade in, from the logo screen's white)
#define FRAME_TIME   (1.0f / 60.0f)
#define CHUNK_FRAMES 16   // (the ring's blocks: one allocation, one read each)
#define RESERVE      (4 * 1024 * 1024) // (graphics memory left free while it plays: its texture, the sounds' buffers)
#define START_FRAMES 90   // (in before it starts, when its preload had no time: the logos skipped)

// The video's frames, read ahead by a thread of their own into a ring of blocks of CHUNK_FRAMES frames in linear memory
// (as many blocks as there's room for, up to the whole video): frame i in slot i % slots once loaded, until released.
static struct {
	FILE*         f;
	VideoHeader   hdr;
	uint8_t**     chunks;
	u32           chunkCount, slots;
	volatile u32  loaded;   // frames read so far
	volatile u32  released; // frames the drawing's done with (their slots the reader's again)
	volatile bool quit, done; // (done: the reader's stopped, at the end or at a failed read)
	Thread        reader;
	u64           readTicks, readBytes; // (the playtest log's: how fast the card gave them)
} V;

static void readerMain(void* arg)
{
	(void)arg;
	crashCatch("video reader");
	while (!V.quit && V.loaded < V.hdr.frameCount) {
		u32 i = V.loaded, slot = i % V.slots, inChunk = slot % CHUNK_FRAMES;
		// (to the block's end: one read, the frames next to each other in memory and in the file)
		u32 n = CHUNK_FRAMES - inChunk;
		if (n > V.hdr.frameCount - i)
			n = V.hdr.frameCount - i;
		if (V.slots - (i - V.released) < n) { // (not that much room yet: the drawing's behind)
			svcSleepThread(4000000);
			continue;
		}
		u64 t0 = svcGetSystemTick();
		size_t got = fread(V.chunks[slot / CHUNK_FRAMES] + (size_t)inChunk * V.hdr.frameBytes, V.hdr.frameBytes, n, V.f);
		V.readTicks += svcGetSystemTick() - t0;
		V.readBytes += (u64)got * V.hdr.frameBytes;
		if (!got) // (a read failed: what's in is what plays)
			break;
		__dmb(); // (the frames in before they're counted)
		V.loaded = i + (u32)got;
	}
	V.done = true;
}

static void videoClose(void)
{
	if (V.reader) {
		V.quit = true;
		threadJoin(V.reader, U64_MAX);
		threadFree(V.reader);
	}
	for (u32 c = 0; c < V.chunkCount; c++)
		linearFree(V.chunks[c]);
	free(V.chunks);
	if (V.f)
		fclose(V.f);
	memset(&V, 0, sizeof(V));
}

bool videoPreload(void)
{
	if (V.f)
		return true;
	memset(&V, 0, sizeof(V));
	char path[256];
	dataPath(INTRO_VIDEO, path, sizeof(path));
	V.f = fopen(path, "rb");
	if (!V.f)
		return false;
	setvbuf(V.f, NULL, _IONBF, 0); // (its reads straight into the ring)
	VideoHeader* h = &V.hdr;
	if (fread(h, sizeof(*h), 1, V.f) != 1 || h->magic != VIDEO_MAGIC || h->version != VIDEO_VERSION ||
	    h->width > TEX_W || h->height > TEX_H || h->width % 8 || h->height % 8 || !h->fps || !h->frameCount ||
	    h->frameBytes != (u32)(h->width / 8) * (h->height / 8) * 32) {
		videoClose();
		return false;
	}
	// The ring: as many blocks as there's room for, up to the whole video
	u32 want = (h->frameCount + CHUNK_FRAMES - 1) / CHUNK_FRAMES;
	size_t chunkBytes = (size_t)CHUNK_FRAMES * h->frameBytes;
	V.chunks = calloc(want, sizeof(*V.chunks));
	while (V.chunks && V.chunkCount < want && linearSpaceFree() >= RESERVE + chunkBytes) {
		uint8_t* c = linearAlloc(chunkBytes);
		if (!c)
			break;
		V.chunks[V.chunkCount++] = c;
	}
	V.slots = V.chunkCount * CHUNK_FRAMES;
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	if (V.chunkCount)
		V.reader = threadCreate(readerMain, NULL, 16 * 1024, prio - 1, -2, false);
	if (!V.reader) {
		videoClose();
		return false;
	}
	return true;
}

void videoCancel(void) { videoClose(); }

// A frame into the texture: its rows of tiles to the texture's tile rows' starts
static void frameToTexture(const uint8_t* frame, C3D_Tex* tex)
{
	u32 rowBytes = (u32)(V.hdr.width / 8) * 32, texRowBytes = (u32)(TEX_W / 8) * 32;
	for (u32 r = 0; r < V.hdr.height / 8u; r++)
		memcpy((uint8_t*)tex->data + r * texRowBytes, frame + r * rowBytes, rowBytes);
	GSPGPU_FlushDataCache(tex->data, (V.hdr.height / 8u) * texRowBytes);
}

bool videoPlayIntro(C3D_RenderTarget* top)
{
	if (!videoPreload())
		return aptMainLoop();
	C3D_Tex tex;
	bool running = aptMainLoop();
	if (C3D_TexInit(&tex, TEX_W, TEX_H, GPU_ETC1)) {
		C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
		memset(tex.data, 0, tex.size); // (black until the first frame)
		GSPGPU_FlushDataCache(tex.data, tex.size);
		const VideoHeader* h = &V.hdr;
		const Tex3DS_SubTexture sub = { h->width, h->height, 0.0f, 1.0f, (float)h->width / TEX_W,
		                                1.0f - (float)h->height / TEX_H };
		const C2D_Image image = { &tex, &sub };

		// StatePlaying: the video and its sound (the music's volume: FinalMusicVolume, VideoVolumeFactor 1) from now,
		// once its first seconds are in (read behind the logos, most often all there is room for already)
		u32 start = START_FRAMES < V.slots ? START_FRAMES : V.slots;
		if (start > h->frameCount)
			start = h->frameCount;
		while (V.loaded < start && !V.done && running && (running = aptMainLoop()))
			svcSleepThread(2000000);
		// (the logos' switch's last update (this context's load), DoneLoading's and _justDoneLoading's: ContextManager
		// returns before its tick, its fade from the logos' white not ticking; StateIdle's first tick starts the video)
		for (int k = 0; k < 3 && running && (running = aptMainLoop()); k++) {
			C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
			C2D_TargetClear(top, C2D_Color32(255, 255, 255, 255));
			C3D_FrameEnd(0);
		}
		audioInit();
		audioPlayMusic(INTRO_MUSIC, NULL, false, false, 1.0f);
		u64 begin = osGetTime();
		u32 shown = 0, passed = 0, waits = 0, current = UINT32_MAX;
		float skipFade = -1; // (StateSkipping: the fade to black, 0 to 1)
		float fadeIn = START_FADE; // (the switch to it from the logos: ContextManager's fade in from white, left)
		while (running && (running = aptMainLoop())) {
			hidScanInput();
			fadeIn = fadeIn > FRAME_TIME ? fadeIn - FRAME_TIME : 0;
			u32 due = (u32)((double)(osGetTime() - begin) / 1000.0 * h->fps), show = UINT32_MAX;
			if (skipFade < 0) {
				if (due >= h->frameCount) // (StateDone: its end)
					break;
				u32 loaded = V.loaded;
				__dmb();
				if (due >= loaded) { // (the card behind: the newest frame in, held)
					waits++;
					due = loaded ? loaded - 1 : UINT32_MAX;
				}
				if (due != UINT32_MAX && due != current) {
					if (current != UINT32_MAX && due > current + 1)
						passed += due - current - 1;
					show = due;
				}
				if (hidKeysDown() & (KEY_A | KEY_START)) { // (CheckSkip)
					skipFade = 0;
					audioStopMusic(SKIP_FADE);
				}
			} else {
				skipFade += FRAME_TIME / SKIP_FADE;
				if (skipFade >= 1)
					break;
			}
			audioTick(FRAME_TIME);
			C3D_FrameBegin(C3D_FRAME_SYNCDRAW); // (the GPU done with the texture: the next frame into it)
			if (show != UINT32_MAX) {
				u32 slot = show % V.slots;
				frameToTexture(V.chunks[slot / CHUNK_FRAMES] + (size_t)(slot % CHUNK_FRAMES) * h->frameBytes, &tex);
				V.released = show + 1; // (it and those before it: the reader's)
				current = show;
				shown++;
			}
			C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
			C2D_SceneBegin(top);
			C2D_DrawImageAt(image, 0, 0, 0.5f, NULL, 1, 1);
			if (skipFade > 0)
				C2D_DrawRectSolid(0, 0, 0.9f, h->width, h->height,
				                  C2D_Color32(0, 0, 0, (u8)(255.0f * (skipFade > 1 ? 1 : skipFade))));
			if (fadeIn > 0)
				C2D_DrawRectSolid(0, 0, 0.9f, h->width, h->height,
				                  C2D_Color32(255, 255, 255, (u8)(int)(fadeIn / START_FADE * 255.0f)));
			C3D_FrameEnd(0);
		}
		// StateDone: SwitchToContext(the main menu, black)
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C3D_FrameEnd(0);
		audioStopMusic(0);
		// (the playtest log: whether the card kept up)
		double readMs = (double)V.readTicks / CPU_TICKS_PER_MSEC;
		playlogNote("opening video: %lu of %lu frames shown, %lu passed over, %lu screen frames waiting for the card; ring "
		            "%lu frames (%.1f MB), read %.1f MB at %.1f MB/s",
		            (unsigned long)shown, (unsigned long)h->frameCount, (unsigned long)passed, (unsigned long)waits,
		            (unsigned long)V.slots, V.slots * (double)h->frameBytes / 1048576.0, V.readBytes / 1048576.0,
		            readMs > 0 ? V.readBytes / 1048576.0 / (readMs / 1000.0) : 0.0);
		playlogFlush(); // (behind the black: not left waiting for a stage to write it)
		C3D_TexDelete(&tex);
	}
	videoClose();
	return running;
}
