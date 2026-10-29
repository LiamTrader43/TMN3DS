// The opening video (VideoContext, GameSettings.OpeningVideoPath "Videos\TMNT_GameIntro"): played after the logos,
// before the title screen. From video/TMNT_GameIntro.etc (include/video_format.h: every frame an ETC1 texture, the GPU's
// own compressed format, 400x240, the game's 16:9 fitted to the screen; nothing to decode) and its soundtrack,
// music/TMNT_GameIntro.mus (tools/pack_video.py). Drawn on the top screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

// Starts reading the video in ahead: a thread of its own fills as much graphics memory as there's room for (up to the
// whole video) from the card, while the logos play, and keeps reading ahead as it plays. False if it can't (no file,
// no memory). Freed when it's played (or by videoCancel).
bool videoPreload(void);
void videoCancel(void);
// Plays the opening video (its preload started first if it wasn't) to its end, or until A or START skips it (a 0.5 s
// fade to black, its sound fading with it), coming in from the logo screen's white; then frees it. Nothing when its
// file isn't there. False if the app is closing.
bool videoPlayIntro(C3D_RenderTarget* top);
