// The opening video (VideoContext, GameSettings.OpeningVideoPath "Videos\TMNT_GameIntro"): played before the title
// screen. From video/TMNT_GameIntro.m1v (MPEG-1, 400x240, the game's 16:9 fitted to the screen) and its soundtrack,
// music/TMNT_GameIntro.mus (tools/pack_video.py). Drawn on the top screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

// Plays the opening video to its end, or until A or START skips it (a 0.5 s fade to black, its sound fading with
// it). Nothing when its file isn't there, or on an Old 3DS. False if the app is closing.
bool videoPlayIntro(C3D_RenderTarget* top);
