// Index sheets: textures of palette indices (L8, or L4 for 15 colors or fewer) drawn in their palette's colors by the
// GPU's fragment lighting (the sheet is its bump map: a texel's value picks a lighting LUT entry; the red, green and
// blue reflection LUTs hold the palette's colors and the Fresnel LUT its alphas). They're drawn through citro2d as
// direct color sheets are, the same quads and tints: only the color its stages read changes (the lighting's secondary
// color in place of the texture's). Half the memory of RGBA5551, a quarter of RGBA8, and one copy for every palette
// row.
#pragma once
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>

// After C2D_Prepare: binds citro2d's shader with the lighting's inputs added (pal2d.v.pica) and measures how this GPU
// turns LUT values into colors (the console and each emulator renderer round differently), drawing every value once.
// False if the measure found a color or alpha no LUT value gives (palSummary says which).
bool palInit(void);
// What palInit measured, for the playtest log
const char* palSummary(void);

// The citro2d draws between palBegin and palDone are of index sheet `tex` (L8 or L4) in `palette` (256 RGBA8, as
// drawn; index 0 clear), whose texels use its first `colors` entries (0: up to its last visible one, the palette made
// of the sheets' own colors). Any other draw ends them (citro2d's draw functions are wrapped: the Makefile's --wrap).
void palBegin(const uint8_t* palette, int colors, const C3D_Tex* tex);
void palDone(void);
// A palette whose colors were changed where they are: the next draw in it puts them in the LUTs again (a palette is
// known by its address)
void palForget(const uint8_t* palette);
// Back to direct color draws (the wrappers call it; a draw outside citro2d's functions needs it first)
void palEnd(void);
