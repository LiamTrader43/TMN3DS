// Stage viewer: scroll through packed stages 1:1 on the top screen.
//
//   D-pad / Circle Pad  scroll (hold B for speed)    L/R    previous/next stage
//   Y                   toggle gameplay object markers
//   START               back to the menu
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage.h"
#include "viewers.h"

static void drawMarkers(const Stage* st, float camX, float camY)
{
	for (uint32_t i = 0; i < st->hdr->objectCount; i++) {
		const TstgObject* o = &st->objects[i];
		float x = o->x - camX, y = o->y - o->z - camY;
		if (x < -8 || y < -8 || x > 408 || y > 248)
			continue;
		u32 color = (o->flags & TSTG_START_OFF) ? C2D_Color32(160, 160, 160, 200) : C2D_Color32(255, 220, 0, 220);
		C2D_DrawRectSolid(x - 3, y - 3, 0.95f, 6, 6, color);
	}
}

// The gameplay object closest to the middle of the screen, for the status display.
static const TstgObject* nearestObject(const Stage* st, float camX, float camY)
{
	const TstgObject* best = NULL;
	float bestD = 60 * 60;
	for (uint32_t i = 0; i < st->hdr->objectCount; i++) {
		const TstgObject* o = &st->objects[i];
		float dx = o->x - (camX + 200), dy = o->y - o->z - (camY + 120);
		if (dx * dx + dy * dy < bestD) {
			bestD = dx * dx + dy * dy;
			best = o;
		}
	}
	return best;
}

void stageViewerRun(C3D_RenderTarget* top)
{
	consoleClear();
	char* const* stagePaths;
	int stageCount = stageFindAll(&stagePaths);
	if (!stageCount) {
		printf("\x1b[31mNo stages found in\n" TMN_DATA_ROOT "stage/\x1b[0m\n\nPress START for the menu.\n");
		while (aptMainLoop()) {
			hidScanInput();
			if (hidKeysDown() & KEY_START)
				return;
			gspWaitForVBlank();
		}
		return;
	}

	Stage st;
	int index = 0;
	bool loaded = false, markers = false, tried = false;
	float camX = 0, camY = 0, frameMs = 0;
	u64 last = osGetTime();
	int statusTimer = 0;

	while (aptMainLoop()) {
		if (!loaded && !tried) {
			tried = true;
			consoleClear();
			printf("Loading %s...\n", stagePaths[index]);
			loaded = stageLoad(&st, stagePaths[index]);
			camX = camY = 0;
			if (!loaded)
				printf("\x1b[31mFailed to load.\x1b[0m L/R for another stage.\n");
		}

		hidScanInput();
		u32 down = hidKeysDown(), held = hidKeysHeld();
		if (down & KEY_START)
			break;
		if (down & (KEY_L | KEY_R)) {
			if (loaded)
				stageFree(&st);
			loaded = tried = false;
			index = (index + (down & KEY_R ? 1 : stageCount - 1)) % stageCount;
			continue;
		}
		if (down & KEY_Y)
			markers = !markers;

		u64 now = osGetTime();
		float dt = (now - last) / 1000.0f;
		last = now;
		if (!loaded) {
			gspWaitForVBlank();
			continue;
		}

		float speed = (held & KEY_B) ? 12 : 4;
		circlePosition cp;
		hidCircleRead(&cp);
		float dx = ((held & KEY_DRIGHT) ? 1 : 0) - ((held & KEY_DLEFT) ? 1 : 0);
		float dy = ((held & KEY_DDOWN) ? 1 : 0) - ((held & KEY_DUP) ? 1 : 0);
		if (abs(cp.dx) > 20) dx = cp.dx / 156.0f;
		if (abs(cp.dy) > 20) dy = -cp.dy / 156.0f;
		// Whole pixels only, so the 1:1 art never shimmers.
		camX = roundf(fminf(fmaxf(camX + dx * speed, 0), fmaxf(st.hdr->playfieldW - 400.0f, 0)));
		camY = roundf(fminf(fmaxf(camY + dy * speed, 0), fmaxf(st.hdr->playfieldH - 240.0f, 0)));

		stageUpdate(&st, dt);

		u64 t0 = svcGetSystemTick();
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		const uint8_t* bg = st.hdr->bgColor;
		C2D_TargetClear(top, C2D_Color32(bg[0], bg[1], bg[2], 255));
		C2D_SceneBegin(top);
		// (No game camera here: parallax centers on the view.)
		stageDraw(&st, camX, camY, camX + 200, camY + 120, NULL, 0);
		if (markers)
			drawMarkers(&st, camX, camY);
		C3D_FrameEnd(0);
		frameMs = frameMs * 0.9f + (svcGetSystemTick() - t0) / (float)CPU_TICKS_PER_MSEC * 0.1f;

		if (--statusTimer <= 0) {
			statusTimer = 15;
			const TstgObject* o = nearestObject(&st, camX, camY);
			printf("\x1b[1;1HTMN3DS stage viewer\x1b[K\n\n");
			printf("stage  %d/%d %s\x1b[K\n", index + 1, stageCount, stagePaths[index] + 6);
			printf("music  %s\x1b[K\n", stageString(&st, st.hdr->music));
			printf("size   %dx%d\x1b[K\n", st.hdr->playfieldW, st.hdr->playfieldH);
			printf("camera %d,%d\x1b[K\n\n", (int)camX, (int)camY);
			printf("sprites %lu  anims %lu  objects %lu\x1b[K\n", st.hdr->spriteCount, st.hdr->animCount,
			       st.hdr->objectCount);
			printf("anim sets loaded %d/%d\x1b[K\n", stageLoadedAnimSets(&st), st.hdr->animSetCount);
			printf("linear free %.1f MB\x1b[K\n", linearSpaceFree() / 1048576.0f);
			printf("frame %.1f ms\x1b[K\n\n", frameMs);
			if (o)
				printf("near: %s\n      %s\x1b[K\n", stageString(&st, o->type), stageString(&st, o->name));
			else
				printf("\x1b[K\n\x1b[K\n");
			printf("\x1b[27;1HPad scroll (B fast)  L/R stage\nY object markers  START menu");
		}
	}
	if (loaded)
		stageFree(&st);
}
