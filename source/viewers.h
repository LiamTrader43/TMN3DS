// Modes reachable from the main menu. Each returns when START is pressed.
#pragma once
#include <citro2d.h>

void animViewerRun(C3D_RenderTarget* top);
void stageViewerRun(C3D_RenderTarget* top);
// The game: from the story intro and the first stage, as the character with that animation folder (NULL: the
// first) in that palette (its texture row), on that difficulty (0 easy, 1 normal, 2 hard). True: the game's over
// (a game over, or the credits) and the title screen's next.
bool gameRun(C3D_RenderTarget* top, const char* animProject, int palette, int difficulty);
