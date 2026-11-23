#include "saveicon.h"

#include <3ds.h>
#include <citro3d.h>

#include "anim.h"
#include "data.h"
#include "font.h"
#include "save.h"

// ContextManager.Tick: the icon's menu ticks every frame; the display timer counts down, and is 3 s again for as long
// as SaveSystem.Saving (its save thread alive: a save being written). RenderUI draws the menu while the timer's on,
// after the fade (over the black too).
#define DISPLAY_TIME 3.0f
#define FRAME_TIME   (1.0f / 60.0f)
// SavingHUD.SaveIcon: an AnimatedObjectControl at the game's (450, 228) on its 480x270 screen, near its bottom right
// corner; moved in by as much as the 3DS screen is smaller, as the HUD's right and bottom parts are
#define ICON_X       (450.0f + (400.0f - 480.0f))
#define ICON_Y       (228.0f + (240.0f - 270.0f))
// (over everything drawn before it: the fades are at depth 1, and an equal depth drawn later wins)
#define ICON_DEPTH   1.0f

static C3D_RenderTarget* gTop;
static AnimSet           gSet;
static Animator          gAnim;
static bool              gReady;
static float             gTimer;
static volatile bool     gNotified;

void saveIconInit(C3D_RenderTarget* top)
{
	gTop = top;
	if (!animLoad(&gSet, "anim/Menu/Saving/Saving.anm", 0))
		return;
	animatorInit(&gAnim, &gSet);
	animatorSetAnim(&gAnim, animFind(&gSet, "Saving")); // (StartAnim)
	gReady = true;
}

void saveIconNotify(void) { gNotified = true; }

void __real_C3D_FrameEnd(u8 flags);

// (every frame's end: the textures still decoding finished first, for the GPU; then the icon's tick and its draw over
// the frame)
void __wrap_C3D_FrameEnd(u8 flags)
{
	dataDecodeFinish();
	if (gReady) {
		animatorTick(&gAnim, FRAME_TIME);
		if (gTimer > 0)
			gTimer -= FRAME_TIME;
		bool notified = gNotified;
		gNotified = false;
		if (saveWasWriting() || notified)
			gTimer = DISPLAY_TIME;
		if (gTimer > 0) {
			C2D_SceneBegin(gTop);
			animDrawFrame(&gSet, 0, animatorFrame(&gAnim), ICON_X, ICON_Y, ICON_DEPTH, false);
		}
	}
	__real_C3D_FrameEnd(flags);
	fontFrameEnd(); // (count textures let go of this frame)
}
