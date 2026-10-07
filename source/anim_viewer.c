// Animation viewer: plays packed animation sets 1:1 on the top screen.
//
//   Left/Right  previous/next animation     L/R     previous/next character
//   Up/Down     palette row                 A       flip
//   X           toggle hitboxes             Y       pause      B  step one frame (paused)
//   START       back to the menu
#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>

#include "anim.h"
#include "viewers.h"

static const char* const kSets[] = {
	"anim/Players/Leonardo/Leonardo.anm",
	"anim/Players/Michelangelo/Michelangelo.anm",
	"anim/Players/Donatello/Donatello.anm",
	"anim/Players/Raphael/Raphael.anm",
	"anim/Players/April/April.anm",
	"anim/Players/Splinter/Splinter.anm",
	"anim/Players/Casey/Casey.anm",
	"anim/Players/Usagi/Usagi.anm",
	"anim/Players/Karai/Karai.anm",
	"anim/Players/Mona/Mona.anm",
	"anim/Players/Mondo/Mondo.anm",
};
#define SET_COUNT (int)(sizeof(kSets) / sizeof(kSets[0]))

#define ORIGIN_X 200
#define ORIGIN_Y 200
#define DEFAULT_PALETTE 1 // row 0 is the editor's debug palette

static void drawBoxes(const AnimSet* set, uint32_t frame, bool flip)
{
	const TanmFrame* f = &set->frames[frame];
	for (int i = 0; i < f->attackCount + f->vulnCount; i++) {
		const TanmBox* b = &set->boxes[f->boxFirst + i];
		int x = flip ? -(b->x + b->w) : b->x;
		u32 color = i < f->attackCount ? C2D_Color32(255, 40, 40, 110) : C2D_Color32(40, 120, 255, 90);
		C2D_DrawRectSolid(ORIGIN_X + x, ORIGIN_Y + b->y, 0.9f, b->w, b->h, color);
	}
}

static void printStatus(const AnimSet* set, const Animator* an, int setIndex, bool flip, bool paused)
{
	const TanmAnim* a = &set->anims[an->anim];
	const TanmFrame* f = &set->frames[animatorFrame(an)];
	consoleClear();
	printf("TMN3DS animation viewer\n\n");
	printf("set     %s\n", kSets[setIndex] + 5);
	printf("anim    %d/%d %s\n", an->anim + 1, set->hdr->animCount, animString(set, a->name));
	printf("frame   %d/%d  %.3fs%s\n", an->frame + 1, a->frameCount, f->duration, an->finished ? " done" : "");
	printf("palette %d/%d   flip %s   %s\n", set->paletteRow, set->hdr->paletteRows, flip ? "on" : "off",
	       paused ? "PAUSED" : "");
	printf("sheets  %d\n\n", set->hdr->sheetCount);
	for (int i = 0; i < f->msgCount; i++) {
		const TanmMsg* m = &set->msgs[f->msgFirst + i];
		printf("%s %s\n", m->kind == TANM_MSG_SOUND ? "snd" : "evt", animString(set, m->data));
	}
	printf("\n\x1b[28;0HL/R char  </> anim  ^/v palette\nA flip  X boxes  Y pause  B step");
}

void animViewerRun(C3D_RenderTarget* top)
{
	consoleClear();
	AnimSet set;
	Animator an;
	int setIndex = 0;
	bool loaded = false, flip = false, boxes = false, paused = false, dirty = true;
	u64 last = osGetTime();

	while (aptMainLoop()) {
		if (!loaded) {
			printf("Loading %s...\n", kSets[setIndex]);
			loaded = animLoad(&set, kSets[setIndex], DEFAULT_PALETTE);
			if (!loaded) {
				printf("\x1b[31mFailed to load. Copy the converted data\nto " TMN_DATA_ROOT "\x1b[0m\n");
				printf("Press L/R to try another, START for menu.\n");
			} else {
				int idle = animFind(&set, "Idle");
				animatorInit(&an, &set);
				animatorSetAnim(&an, idle < 0 ? 0 : idle);
				dirty = true;
			}
		}

		hidScanInput();
		u32 down = hidKeysDown();
		if (down & KEY_START)
			break;
		if (down & (KEY_L | KEY_R)) {
			if (loaded)
				animFree(&set);
			loaded = false;
			setIndex = (setIndex + (down & KEY_R ? 1 : SET_COUNT - 1)) % SET_COUNT;
			consoleClear();
			continue;
		}

		u64 now = osGetTime();
		float dt = (now - last) / 1000.0f;
		last = now;
		if (!loaded) {
			gspWaitForVBlank();
			continue;
		}

		int animCount = set.hdr->animCount;
		if (down & KEY_DRIGHT) { animatorSetAnim(&an, (an.anim + 1) % animCount); dirty = true; }
		if (down & KEY_DLEFT)  { animatorSetAnim(&an, (an.anim + animCount - 1) % animCount); dirty = true; }
		if (set.hdr->paletteRows && (down & (KEY_DUP | KEY_DDOWN))) {
			int rows = set.hdr->paletteRows;
			animSetPalette(&set, (set.paletteRow + (down & KEY_DUP ? 1 : rows - 1)) % rows);
			dirty = true;
		}
		if (down & KEY_A) { flip = !flip; dirty = true; }
		if (down & KEY_X) boxes = !boxes;
		if (down & KEY_Y) { paused = !paused; dirty = true; }

		int before = an.frame;
		bool wasFinished = an.finished;
		if (!paused)
			animatorTick(&an, dt);
		else if (down & KEY_B)
			animatorTick(&an, an.delay); // runs out the current frame

		if (an.frame != before || an.finished != wasFinished)
			dirty = true;
		if (dirty) {
			printStatus(&set, &an, setIndex, flip, paused);
			dirty = false;
		}

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(40, 40, 48, 255));
		C2D_SceneBegin(top);
		C2D_DrawRectSolid(0, ORIGIN_Y, 0.1f, 400, 1, C2D_Color32(90, 90, 110, 255));
		animDrawFrame(&set, 0, animatorFrame(&an), ORIGIN_X, ORIGIN_Y, 0.5f, flip);
		if (boxes)
			drawBoxes(&set, animatorFrame(&an), flip);
		C3D_FrameEnd(0);
	}

	if (loaded)
		animFree(&set);
}
