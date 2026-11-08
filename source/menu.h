// A game menu packed by tools/pack_menu.py (menu/<Name>.mnu): its controls, children flattened (their positions
// already the screen's), and what animated controls, gauges and tiled controls need.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "font.h"

typedef struct {
	char    name[32], type[24], font[24], text[64], overrideString[32];
	float   x, y, scale;
	int32_t alignment; // 0 left, 1 centered, 2 right
	uint8_t textColor[4], outlineColor[4], innerOutlineColor[4], outerOutlineColor[4], textColor2[4], boxColor[4];
	int32_t box[4];
	int32_t visible;
	float   dropShadowOffset[2];
	uint8_t dropShadowColor[4];
	int32_t parent;
} MenuControlData;
_Static_assert(sizeof(MenuControlData) == 252, "MenuControlData must match tools/pack_menu.py");

// MenuControlExt.flags
enum {
	MENU_BG_LEFT = 1, MENU_BG_RIGHT = 2, MENU_BAR_LEFT = 4, MENU_BAR_RIGHT = 8, MENU_BG_START_VISIBLE = 16,
	MENU_BAR_START_VISIBLE = 32, MENU_FLIPPED = 64,
};
// AnimatedGaugeBar's animations, in MenuControlExt.gaugeAnims
enum { GAUGE_BG_LEFT, GAUGE_BG_MIDDLE, GAUGE_BG_RIGHT, GAUGE_BAR_LEFT, GAUGE_BAR, GAUGE_BAR_RIGHT, GAUGE_BAR_TIP };

typedef struct {
	char    animPath[96], startAnim[32];
	int32_t palette, startAnimFrame, width, flags;
	char    gaugeAnims[7][32];
	int32_t barOffsetWidth;
	float   repeat[2], tileOffset[2];
	uint8_t startAnimColor[4];
	float   textOffset[2];
	int32_t textCase; // 0 normal, 1 lowercase, 2 uppercase
	char    formatString[16];
	uint8_t pad[4];
} MenuControlExt;
_Static_assert(sizeof(MenuControlExt) == 424, "MenuControlExt must match tools/pack_menu.py");

typedef struct {
	void*                  blob;
	const MenuControlData* controls;
	const MenuControlExt*  ext; // (NULL: an older file without them)
	int                    count;
} Menu;

bool menuLoad(Menu* m, const char* name);
// The same from a copy of a menu file already in memory (menu/<name>.mnu's bytes)
bool menuLoadCopy(Menu* m, const void* file, size_t size);
void menuFree(Menu* m);
// GameMenu.GetMenuObjectByName / GetChildObject: the control's index (-1 if none). Within `parent` (-1: anywhere),
// counting nested children too.
int  menuFind(const Menu* m, const char* name, int parent);
bool menuIsInside(const Menu* m, int control, int parent);

// The control's color (u32 as C2D_Color32 builds it).
uint32_t menuColor(const uint8_t c[4]);

// Renderer.DrawTextAligned (the position rounded, as DrawText does): left, centered (half the width rounded up) or
// right of x.
void menuDrawTextAligned(const GameFont* f, const char* text, float x, float y, int alignment, float scale,
                         uint32_t color, uint32_t outline);
// MenuTitleHeader.Render: the outer outline color around the text 3 px out, the inner outline color within 2 px,
// then the text in its gradient (color at its top to color2 at its bottom).
void menuDrawTitle(const GameFont* f, const char* text, float x, float y, int alignment, float scale, uint32_t color,
                   uint32_t color2, uint32_t inner, uint32_t outer);
