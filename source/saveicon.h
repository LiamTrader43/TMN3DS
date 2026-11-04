// ContextManager's saving icon (Menu\Project\SavingHUD): shown for 3 s from the last moment a save was being written,
// over everything on the top screen. Every frame the app shows ticks and draws it (C3D_FrameEnd is wrapped), whatever
// is on screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

// Loads the icon's animation (kept for good: ~4 KB) and starts it; the top screen's target to draw it on
void saveIconInit(C3D_RenderTarget* top);
// A save other than the story save written now (the settings: SettingsSaveGame's)
void saveIconNotify(void);
