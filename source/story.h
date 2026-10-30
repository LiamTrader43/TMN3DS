// Story mode (GameMode.Story): from the main menu's Story to the world map and its stages, and back.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "frontend.h"

// A story game with the character select's pick (a new story: the story intro and the first stage first; else the
// world map) until it goes back to the main menu (true) or the app closes (false)
bool storyRun(C3D_RenderTarget* top, FrontendChoice* choice);
