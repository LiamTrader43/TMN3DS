// Story mode (GameMode.Story): from the main menu's Story to the world map and its stages, and back.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "frontend.h"

// A story game with the character select's pick (a new story: the story intro and the first stage first; else the
// world map) until it goes back to the main menu (true) or the app closes (false)
bool storyRun(C3D_RenderTarget* top, FrontendChoice* choice);
// A story co-op game (a story party's, coop as the party left it, every player's save in it): the world map in step on
// every 3DS on the host's save and buttons, and its stages, until the game's over for the party (coop->ended); false if
// the app is closing
struct GameCoop;
bool storyRunCoop(C3D_RenderTarget* top, FrontendChoice* choice, struct GameCoop* coop);
