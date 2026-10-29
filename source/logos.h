// The logo screen (LogoScreen, GameSettings.GameContextLogo): the Tribute, Dotemu and Nickelodeon logos before the
// opening video, at boot and when the title screen's been left alone 30 seconds. Drawn on the top screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

// Their graphics in (with the menus, before anything's shown) and out
void logosLoad(void);
void logosFree(void);
// Plays the logos to their end (5 s each; any button skips one), from black, ending faded to white for the opening
// video (their graphics loaded first if they weren't, and kept). False if the app is closing.
bool logosRun(C3D_RenderTarget* top);
