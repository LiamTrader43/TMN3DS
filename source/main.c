// TMN3DS: Shredder's Revenge engine reimplementation for the New Nintendo 3DS.
// For now the app is a menu of a movement test and debug viewers for the converted game data.
#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>

#include "data.h"
#include "frontend.h"
#include "stage.h"
#include "video.h"
#include "viewers.h"

// Memory split: libctru's default caps the linear heap (where textures live) at 32 MB, too little for a
// stage's sheets plus a character's. Fixing the regular heap's size instead hands everything else to the
// linear heap. The regular heap holds file data (the largest stage file is under 6 MB).
u32 __ctru_heap_size = 16 * 1024 * 1024;

static void printMenu(void)
{
	consoleClear();
	printf("TMN3DS\n\n");
	printf("  A      Play (title screen)\n");
	printf("  X      Stage viewer\n");
	printf("  B      Animation viewer\n");
	printf("  START  Exit\n\n");
	printf("Data is read from\n" TMN_DATA_ROOT "\n\n");
	dataPrintMemoryFree();
	printf("\n");
}

// The title screen and the game from it, over and over (the game over or the credits: the title screen again); false
// when the main menu's Exit was picked (the app closes)
static bool play(C3D_RenderTarget* top)
{
	FrontendChoice choice;
	while (frontendRun(top, &choice) && gameRun(top, choice.animProject, choice.palette, choice.difficulty))
		;
	return !choice.exitGame;
}

int main(void)
{
	// New 3DS: run at 804 MHz with the L2 cache (homebrew otherwise gets the old model's 268 MHz). No effect on an
	// old 3DS.
	osSetSpeedupEnable(true);
	gfxInitDefault();
	// (with the stereoscopic 3D built in, twice the defaults: a stage's frame in 3D is drawn once for each eye, in one
	// frame)
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * (STEREO_3D_ON ? 2 : 1));
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS * (STEREO_3D_ON ? 2 : 1));
	C2D_Prepare();
	consoleInit(GFX_BOTTOM, NULL);
	C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);

	frontendLoadSettings(); // (the options' volumes and shaking, as last saved)
	// (the opening video, then straight into the title screen; leaving it shows this menu)
	bool closing = videoPlayIntro(top) && !play(top);
	if (!closing)
		printMenu();
	while (!closing && aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown();
		if (down & KEY_START)
			break;
		if (down & (KEY_A | KEY_B | KEY_X)) {
			if (down & KEY_A) {
				if (!play(top))
					break;
			} else if (down & KEY_X)
				stageViewerRun(top);
			else
				animViewerRun(top);
			printMenu();
		}

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C3D_FrameEnd(0);
	}

	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
}
