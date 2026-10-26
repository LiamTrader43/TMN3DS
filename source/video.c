#include "video.h"

#include <3ds.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "data.h"

#pragma GCC optimize("O3") // (the decoder: as fast as it goes)
#define PL_MPEG_IMPLEMENTATION
#include "third_party/pl_mpeg.h"
#pragma GCC reset_options

#define INTRO_VIDEO TMN_DATA_ROOT "video/TMNT_GameIntro.m1v"
#define INTRO_MUSIC "TMNT_GameIntro"
#define VIDEO_W     400
#define VIDEO_H     240
#define TEX_W       512
#define TEX_H       256
#define SKIP_FADE   0.5f // (VideoContext.SKIP_FADE_OUT_DURATION)
#define FRAME_TIME  (1.0f / 60.0f)
#define SLOTS       4    // (frames decoded ahead)

// A decoded frame's pixels, linear (BGR, as the GPU's RGB8 keeps them), turned into the texture's tiles by the GPU
#define TRANSFER_FLAGS                                                                                                 \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |                                   \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |                    \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

// The decoder runs on a core of its own (the New 3DS's third; else the main one), up to SLOTS frames ahead: the
// frames it decoded, copied out of it, in order, for the drawing to show as their times come (a ring: the decoder
// fills slot head, the drawing takes slot tail)
typedef struct {
	plm_frame_t frame; // (its planes: copies)
	bool        last;  // (no frame: the video's end)
} Slot;

static struct {
	plm_video_t*  video;
	Slot          slots[SLOTS];
	volatile u32  head, tail;
	volatile bool quit;
} V;

static bool planeCopy(plm_plane_t* to, const plm_plane_t* from)
{
	size_t size = (size_t)from->width * from->height;
	if (!to->data) {
		to->data = malloc(size);
		if (!to->data)
			return false;
	}
	to->width = from->width;
	to->height = from->height;
	memcpy(to->data, from->data, size);
	return true;
}

static void decodeThread(void* arg)
{
	(void)arg;
	while (!V.quit) {
		if (V.head - V.tail >= SLOTS) { // (all full: the drawing's behind)
			svcSleepThread(2000000);
			continue;
		}
		Slot* s = &V.slots[V.head % SLOTS];
		plm_frame_t* f = plm_video_decode(V.video);
		s->last = !f || !planeCopy(&s->frame.y, &f->y) || !planeCopy(&s->frame.cr, &f->cr) ||
		          !planeCopy(&s->frame.cb, &f->cb);
		if (!s->last) {
			s->frame.time = f->time;
			s->frame.width = f->width;
			s->frame.height = f->height;
		}
		__dmb(); // (the slot written before it's handed over)
		V.head++;
		if (s->last)
			return;
	}
}

static void transfer(uint8_t* pixels, C3D_Tex* tex)
{
	GSPGPU_FlushDataCache(pixels, TEX_W * TEX_H * 3);
	C3D_SyncDisplayTransfer((u32*)pixels, GX_BUFFER_DIM(TEX_W, TEX_H), (u32*)tex->data, GX_BUFFER_DIM(TEX_W, TEX_H),
	                        TRANSFER_FLAGS);
}

bool videoPlayIntro(C3D_RenderTarget* top)
{
	if (!dataIsNew3DS()) // (the port's Old 3DS cut: its CPU can't decode it in time)
		return aptMainLoop();
	plm_buffer_t* buffer = plm_buffer_create_with_filename(INTRO_VIDEO);
	if (!buffer)
		return aptMainLoop();
	memset(&V, 0, sizeof(V));
	V.video = plm_video_create_with_buffer(buffer, 1);
	uint8_t* pixels = linearAlloc(TEX_W * TEX_H * 3);
	C3D_Tex tex;
	bool texOk = C3D_TexInit(&tex, TEX_W, TEX_H, GPU_RGB8);
	Thread thread = NULL;
	if (V.video && pixels && texOk) {
		s32 prio = 0x30;
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		thread = threadCreate(decodeThread, NULL, 32 * 1024, prio - 1, 2, false);
		if (!thread)
			thread = threadCreate(decodeThread, NULL, 32 * 1024, prio - 1, -2, false);
	}
	bool running = aptMainLoop();
	if (thread) {
		C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);
		memset(pixels, 0, TEX_W * TEX_H * 3);
		transfer(pixels, &tex); // (black until the first frame)
		const Tex3DS_SubTexture sub = { VIDEO_W, VIDEO_H, 0.0f, 1.0f, (float)VIDEO_W / TEX_W,
		                                1.0f - (float)VIDEO_H / TEX_H };
		const C2D_Image image = { &tex, &sub };

		// StatePlaying: the video and its sound (the music's volume: FinalMusicVolume, VideoVolumeFactor 1) from now,
		// once the decoder's ahead
		audioInit();
		while (V.head < SLOTS && !(V.head > 0 && V.slots[(V.head - 1) % SLOTS].last) && aptMainLoop())
			svcSleepThread(2000000);
		audioPlayMusic(INTRO_MUSIC, NULL, false, false, 1.0f);
		u64 start = osGetTime();
		float skipFade = -1; // (StateSkipping: the fade to black, 0 to 1)
		while ((running = aptMainLoop())) {
			hidScanInput();
			float elapsed = (float)(osGetTime() - start) / 1000.0f;
			if (skipFade < 0) {
				// (the frame due by now; one the next one, decoded already, is due for too is passed over)
				while (V.head - V.tail >= 2 && !V.slots[(V.tail + 1) % SLOTS].last &&
				       V.slots[(V.tail + 1) % SLOTS].frame.time <= elapsed)
					V.tail++;
				if (V.head != V.tail) {
					__dmb();
					Slot* s = &V.slots[V.tail % SLOTS];
					if (s->last) // (StateDone: its end)
						break;
					if (s->frame.time <= elapsed) {
						plm_frame_to_bgr(&s->frame, pixels, TEX_W * 3);
						transfer(pixels, &tex);
						V.tail++;
					}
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
			C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
			C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
			C2D_SceneBegin(top);
			C2D_DrawImageAt(image, 0, 0, 0.5f, NULL, 1, 1);
			if (skipFade > 0)
				C2D_DrawRectSolid(0, 0, 0.9f, VIDEO_W, VIDEO_H,
				                  C2D_Color32(0, 0, 0, (u8)(255.0f * (skipFade > 1 ? 1 : skipFade))));
			C3D_FrameEnd(0);
		}
		// StateDone: SwitchToContext(the main menu, black)
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C3D_FrameEnd(0);
		audioStopMusic(0);
		V.quit = true;
		threadJoin(thread, U64_MAX);
		threadFree(thread);
	}
	if (V.video)
		plm_video_destroy(V.video);
	for (int i = 0; i < SLOTS; i++) {
		free(V.slots[i].frame.y.data);
		free(V.slots[i].frame.cr.data);
		free(V.slots[i].frame.cb.data);
	}
	linearFree(pixels);
	if (texOk)
		C3D_TexDelete(&tex);
	return running;
}
