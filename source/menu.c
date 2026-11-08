#include "menu.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"

// The menu file in b (taken: freed by menuFree, or here if it isn't one)
static bool menuParse(Menu* m, uint8_t* b, size_t size)
{
	if (!b || size < 8 || memcmp(b, "TMNU", 4) != 0) {
		free(b);
		return false;
	}
	uint32_t count;
	memcpy(&count, b + 4, 4);
	size_t records = 8 + (size_t)count * sizeof(MenuControlData);
	if (size < records) {
		free(b);
		return false;
	}
	m->blob = b;
	m->controls = (const MenuControlData*)(b + 8);
	m->count = (int)count;
	if (size >= records + 4 + (size_t)count * sizeof(MenuControlExt) && !memcmp(b + records, "TMNX", 4))
		m->ext = (const MenuControlExt*)(b + records + 4);
	return true;
}

bool menuLoad(Menu* m, const char* name)
{
	memset(m, 0, sizeof(*m));
	char path[96];
	snprintf(path, sizeof(path), "menu/%s.mnu", name);
	size_t size;
	uint8_t* b = dataReadFile(path, &size);
	return menuParse(m, b, size);
}

bool menuLoadCopy(Menu* m, const void* file, size_t size)
{
	memset(m, 0, sizeof(*m));
	uint8_t* b = size ? malloc(size) : NULL;
	if (b)
		memcpy(b, file, size);
	return menuParse(m, b, size);
}

void menuFree(Menu* m)
{
	free(m->blob);
	memset(m, 0, sizeof(*m));
}

bool menuIsInside(const Menu* m, int control, int parent)
{
	if (parent < 0)
		return true;
	for (int k = m->controls[control].parent, guard = 0; k >= 0 && guard < 16; k = m->controls[k].parent, guard++)
		if (k == parent)
			return true;
	return false;
}

int menuFind(const Menu* m, const char* name, int parent)
{
	for (int i = 0; i < m->count; i++)
		if (!strcmp(m->controls[i].name, name) && menuIsInside(m, i, parent))
			return i;
	return -1;
}

uint32_t menuColor(const uint8_t c[4])
{
	return (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
}

void menuDrawTitle(const GameFont* f, const char* text, float x, float y, int alignment, float scale, uint32_t color,
                   uint32_t color2, uint32_t inner, uint32_t outer)
{
	if (!f || !text[0])
		return;
	x = floorf(x);
	y = floorf(y);
	float w = fontMeasureWidth(f, text);
	float left = alignment == 1 ? x - ceilf(w * 0.5f) * scale : alignment == 2 ? x - w * scale : x;
	// (the outline's 49 stamps as the rectangles they come to, when they can be)
	if (scale == 1 && fontDrawTitleOutline(f, text, left, y, inner, outer, 0.9f)) {
		fontDrawGradient(f, text, roundf(left), roundf(y), scale, color, color2, 0.9f);
		return;
	}
	for (int pass = 0; pass < 3; pass++)
		for (int j = -3; j <= 3; j++)
			for (int k = -3; k <= 3; k++) {
				int aj = abs(j), ak = abs(k);
				float px = roundf(left + (float)j), py = roundf(y + (float)k);
				if (pass == 0 && (aj >= 3 || ak >= 3))
					fontDraw(f, text, px, py, scale, outer, 0, 0.9f);
				else if (pass == 1 && aj < 3 && ak < 3)
					fontDraw(f, text, px, py, scale, inner, 0, 0.9f);
				else if (pass == 2 && j == 0 && k == 0)
					fontDrawGradient(f, text, px, py, scale, color, color2, 0.9f);
			}
}

void menuDrawTextAligned(const GameFont* f, const char* text, float x, float y, int alignment, float scale,
                         uint32_t color, uint32_t outline)
{
	if (!f || !text[0])
		return;
	if (alignment == 1)
		x -= ceilf(fontMeasureWidth(f, text) * 0.5f) * scale;
	else if (alignment == 2)
		x -= fontMeasureWidth(f, text) * scale;
	fontDraw(f, text, roundf(x), roundf(y), scale, color, outline, 0.9f);
}
