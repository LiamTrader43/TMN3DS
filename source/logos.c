#include "logos.h"

#include <3ds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "animdata.h"
#include "audio.h"
#include "data.h"

#define FRAME_TIME    (1.0f / 60.0f)
#define SCREEN_W      400
#define SCREEN_H      240
#define GAME_W        480 // (the game's screen: the 3DS's top screen shows its middle)
#define GAME_H        270
#define DEPTH         0.9f
#define LOGO_DURATION 5.0f
#define LOGO_COUNT    3
// SomeonePressedSomething (allowMouseClick, not allowMoving): a button, or a touch for the click
#define ANY_BUTTON    (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_START | KEY_SELECT | KEY_TOUCH)
#define WHITE         C2D_Color32(255, 255, 255, 255)
#define BLACK         C2D_Color32(0, 0, 0, 255)

// LogoScreen.logos: Tribute's and Dotemu's animations (their first, at their place on the game's screen) with their
// sound effects; Nickelodeon's HD picture (menu/NickelodeonLogo: tools/pack_logos.py, at its size on the game's screen),
// centered. Each on white, 5 s.
static const struct {
	const char* anim;  // (NULL: the picture)
	const char* sound; // (music/<sound>.mus; NULL: none)
	float       x, y;
} kLogos[LOGO_COUNT] = {
	{ "anim/Global/Tribute/Tribute.anm", "TributeLogoSFX", 112, 95 },
	{ "anim/Global/Dotemu/Dotemu.anm", "DotEmuLogoSFX", 145, 23 },
	{ NULL, NULL, 0, 0 },
};

// ContextManager's fade (FadeFX: ColorFadeFX over the screen)
typedef enum { FADED_IN, FADING_IN, FADING_OUT, FADED_OUT } FadeState;
typedef struct {
	FadeState state;
	float     duration, timer;
	u32       color;
	bool      changed; // (FadeStateChanged: set by a change, cleared as it ticks)
} Fade;

static void fadeSet(Fade* f, FadeState s)
{
	f->state = s;
	f->changed = true;
}

// StartFade: out to `color`
static void fadeOut(Fade* f, float duration, u32 color)
{
	if (duration > 0) {
		f->duration = f->timer = duration;
		fadeSet(f, FADING_OUT);
	} else {
		fadeSet(f, FADED_OUT);
	}
	f->color = color;
}

// StopFade: back in
static void fadeIn(Fade* f, float duration)
{
	if (duration > 0) {
		fadeSet(f, FADING_IN);
		f->duration = f->timer = duration;
	} else {
		fadeSet(f, FADED_IN);
	}
}

static void fadeTick(Fade* f, float dt)
{
	f->changed = false;
	if (f->state == FADING_IN || f->state == FADING_OUT) {
		f->timer -= dt;
		if (f->timer <= 0)
			fadeSet(f, f->state != FADING_IN ? FADED_OUT : FADED_IN);
	}
}

// CurrentFadeIntensity
static float fadeIntensity(const Fade* f)
{
	float progress = f->duration == 0 ? 0 : fminf(fmaxf(f->timer / f->duration, 0), 1);
	switch (f->state) {
	case FADED_OUT:  return 1;
	case FADING_OUT: return 1 - progress;
	case FADING_IN:  return progress;
	default:         return 0;
	}
}

typedef struct {
	AnimSet  data, view;
	Animator anim;
	bool     ok;
} LogoAnim;

static bool loadAnim(LogoAnim* l, const char* path)
{
	size_t size;
	void* blob = dataReadFile(path, &size);
	if (!blob)
		return false;
	if (!animDataParse(&l->data, blob, size)) {
		free(blob);
		return false;
	}
	// (AnimationTextureIDMin's row; every sheet in now, not as it's first drawn)
	l->ok = animLoadSheets(&l->view, &l->data, 1) && animLoadAllSheets(&l->view);
	return l->ok;
}

static void freeAnim(LogoAnim* l)
{
	if (l->ok)
		animFreeSheets(&l->view);
	if (l->data.blob)
		animDataFree(&l->data);
	l->ok = false;
}

// The logos' graphics (logosLoad's)
static struct {
	bool     loaded;
	LogoAnim anims[LOGO_COUNT];
	C3D_Tex  picture;
	int      picW, picH;
	bool     pictureOk;
} G;

void logosLoad(void)
{
	if (G.loaded)
		return;
	memset(&G, 0, sizeof(G));
	for (int i = 0; i < LOGO_COUNT; i++)
		if (kLogos[i].anim)
			loadAnim(&G.anims[i], kLogos[i].anim);
	size_t size;
	uint16_t* wh = dataReadFile("menu/NickelodeonLogo.btn", &size);
	if (wh && size >= 4 && dataLoadTexture("menu/NickelodeonLogo.t3x", &G.picture)) {
		G.picW = wh[0];
		G.picH = wh[1];
		G.pictureOk = true;
	}
	free(wh);
	G.loaded = true;
}

void logosFree(void)
{
	if (!G.loaded)
		return;
	for (int i = 0; i < LOGO_COUNT; i++)
		freeAnim(&G.anims[i]);
	if (G.pictureOk)
		C3D_TexDelete(&G.picture);
	memset(&G, 0, sizeof(G));
}

// LogoScreen's state
typedef struct {
	int   current, next; // (current -1: none)
	float logoTimer;
	bool  startedSound, skippedLast;
} Logos;

// LoadNextLogo
static void loadNextLogo(Logos* l)
{
	l->current = l->next < LOGO_COUNT ? l->next : -1;
	if (l->current < 0)
		return;
	LogoAnim* a = &G.anims[l->current];
	if (a->ok)
		animatorInit(&a->anim, &a->data);
	l->logoTimer = LOGO_DURATION;
	l->startedSound = false;
	l->next++;
}

bool logosRun(C3D_RenderTarget* top)
{
	audioInit();
	logosLoad(); // (most often in already: loaded with the menus)
	Logos l = { .current = -1 };
	LogoAnim* anims = G.anims;
	C3D_Tex* picture = &G.picture;
	int picW = G.picW, picH = G.picH;
	bool pictureOk = G.pictureOk;

	// Switched to faded out to black (SwitchToContext's: at boot at once, from the title screen after its own fade);
	// Init loads the first logo, and the switch done, ContextManager.DoneLoading fades it in (0.3 s: after Init's 1 s
	// request, the one that counts)
	Fade fade = { 0 };
	fadeOut(&fade, 0, BLACK);
	loadNextLogo(&l);
	fadeIn(&fade, 0.3f);
	bool leaving = false, running;
	int skips = 2;             // (DoneLoading's update and _justDoneLoading's: ContextManager returns before the screen)
	bool loadingFadeIn = true; // (LoadingState.FadeIn: the update after that fade's in returns too)
	while ((running = aptMainLoop())) {
		hidScanInput();
		u32 down = hidKeysDown();
		// ContextManager.Tick: its returns before the screen's tick (the load's two updates, the one after its fade in's
		// in), the switch to the video once faded out, the fade, then the screen (not while it's switching)
		bool ticked = true;
		if (skips > 0) {
			skips--;
			ticked = false;
		} else if (fade.changed && fade.state == FADED_OUT && leaving) {
			break;
		} else if (fade.changed && fade.state == FADED_IN && loadingFadeIn) {
			loadingFadeIn = false;
			ticked = false;
		} else {
			fadeTick(&fade, FRAME_TIME);
		}
		int current = l.current;
		if (ticked && !leaving && current >= 0) {
			// LogoScreen.Tick
			if (fade.state == FADED_IN) {
				if (!l.startedSound && kLogos[current].sound) {
					audioPlaySoundStream(kLogos[current].sound);
					l.startedSound = true;
				}
				if (anims[current].ok)
					animatorTick(&anims[current].anim, FRAME_TIME);
				if (l.logoTimer > 0)
					l.logoTimer -= FRAME_TIME;
				bool pressed = (down & ANY_BUTTON) != 0;
				if (l.logoTimer <= 0 || pressed) {
					if (l.startedSound)
						audioStopMusic(0); // (its sound cut off if it's still playing)
					l.skippedLast = pressed;
					// the next logo after a fade to white, or, the last one done, the opening video (VideoContext)
					fadeOut(&fade, l.skippedLast ? 0.1f : 0.5f, WHITE);
					leaving = l.next >= LOGO_COUNT;
				}
			} else if (fade.state == FADED_OUT) {
				loadNextLogo(&l);
				fadeIn(&fade, l.skippedLast ? 0.3f : 0.5f);
				l.skippedLast = false;
			}
		}
		audioTick(FRAME_TIME);
		current = l.current;

		// LogoScreen.Render on its clear color, then the fade
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		gfxSet3D(false);
		C2D_TargetClear(top, WHITE);
		C2D_SceneBegin(top);
		float ox = (float)(SCREEN_W - GAME_W) / 2, oy = (float)(SCREEN_H - GAME_H) / 2;
		if (current >= 0 && kLogos[current].anim) {
			if (anims[current].ok)
				animDrawFrame(&anims[current].view, 0, animatorFrame(&anims[current].anim), ox + kLogos[current].x,
				              oy + kLogos[current].y, DEPTH, false);
		} else if (current >= 0 && pictureOk) {
			// (centered on the screen, as the HD pass draws it on the game's)
			Tex3DS_SubTexture sub = {
				.width = (u16)picW, .height = (u16)picH, .left = 0, .right = (float)picW / picture->width, .top = 1.0f,
				.bottom = 1.0f - (float)picH / picture->height,
			};
			C2D_Image img = { picture, &sub };
			C2D_DrawImageAt(img, floorf((SCREEN_W - picW) / 2.0f), floorf((SCREEN_H - picH) / 2.0f), DEPTH, NULL, 1, 1);
		}
		float k = fadeIntensity(&fade);
		if (fade.state != FADED_IN && (fade.color >> 24))
			C2D_DrawRectSolid(0, 0, DEPTH, SCREEN_W, SCREEN_H,
			                  (fade.color & 0x00FFFFFF) | ((u32)(int)(k * (float)(fade.color >> 24) / 255.0f * 255.0f) << 24));
		C3D_FrameEnd(0);
		animNextFrame();
	}
	audioStopMusic(0);
	return running;
}
