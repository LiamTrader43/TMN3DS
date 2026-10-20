// Loading animation sets with their sheets, and drawing them (3DS side; data and animator in animdata.h).
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "animdata.h"
#include "data.h"

// path is relative to TMN_DATA_ROOT, e.g. "anim/Players/Leonardo/Leonardo.anm".
// paletteRow is ignored for direct-color sets.
bool animLoad(AnimSet* set, const char* path, int paletteRow);
void animFree(AnimSet* set);
// Re-applies a different palette row to an indexed set's sheets.
bool animSetPalette(AnimSet* set, int paletteRow);
// Makes `view` a drawable copy of the data-only set `data` (sharing its parsed data, which must outlive it)
// with its own sheets in palette row paletteRow (clamped to the set's rows). Free with animFreeSheets.
// Its sheets load one at a time, the first time something drawn needs one (or with the calls below):
// big sets of which only a few animations play don't use up the memory.
bool animLoadSheets(AnimSet* view, const AnimSet* data, int paletteRow);
// The same in one of several palette rows a level draws a set in (`rows`): the first such view (owner NULL)
// holds the sheets, and the others (owner: that one) share them; only the colors that differ between the rows
// are per view (see AnimSet.masks). Falls back to animLoadSheets when the rows differ in too many colors.
bool animLoadSheetsShared(AnimSet* view, const AnimSet* data, int paletteRow, const int* rows, int rowCount,
                          const AnimSet* owner);
// When a sheet doesn't fit in memory, `evict` is asked to free another (one not used lately) and the load is
// retried while it does. animNextFrame advances the use stamps.
void     animSetSheetEvictor(bool (*evict)(void));
void     animNextFrame(void);
uint32_t animFrameStamp(void);
// Sheets loaded since the last reset (after a level's preload: what it missed), and the last one's name.
void     animResetLateLoads(void);
int      animLateLoads(const char** last);
// Puts the count back (loads during a loading screen, such as an ending's own, aren't late)
void     animSetLateLoads(int count, const char* last);
// Each late load also goes to the playtest log (playlog.h) while this is on (a stage playing); returns what it was
bool     animSetLateLogging(bool on);
// Loads all of a view's sheets now; false if any failed.
bool animLoadAllSheets(AnimSet* view);
// The sheets that failed to load (out of memory: a preload with the title card still held) tried again now; how
// many loaded
int  animRetryFailedSheets(AnimSet* view);
// Loads now the sheets an animation's frames use.
void animLoadAnimSheets(AnimSet* view, int anim);
void animFreeSheets(AnimSet* view);

// Draws frame `frame` (absolute index into set->frames) with its origin at (x, y).
void animDrawFrame(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX);
// Between these, frames are drawn in the game's Flash tint mode: each pixel toward min(its lightness + color, 1) by
// blend (pass the tint those draws get as C2D_PlainImageTint(color, blend)).
void animBeginFlash(u32 color, float blend);
void animEndFlash(void);
// ...with a tint over it (NULL for none).
void animDrawFrameTinted(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                         const C2D_ImageTint* tint);
// ...only its first clipWidth columns (from its rectangle's left: the game's frame drawn with a smaller size, as
// gauges draw their bars' last units), unflipped.
void animDrawFrameClipped(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth,
                          float clipWidth, const C2D_ImageTint* tint);
// ...multiplied by a color (Animator.AnimColor; white: as it is), and clipped as above unless clipWidth < 0.
void animDrawFrameColored(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                          float clipWidth, u32 color);
// ...unflipped, only its part within [clipL, clipR) x [clipT, clipB) (screen pixels).
void animDrawFrameRect(const AnimSet* set, uint32_t frame, float x, float y, float depth, float clipL, float clipT,
                       float clipR, float clipB);
// ...scaled around its origin (Animator.Scale, as SpriteBatch draws it).
void animDrawFrameScaled(const AnimSet* set, int variant, uint32_t frame, float x, float y, float depth, bool flipX,
                         float scale, const C2D_ImageTint* tint);
// ...mirrored vertically too and rotated (radians, clockwise on screen) around its origin, as the game's
// particles are.
void animDrawFrameEx(const AnimSet* set, uint32_t frame, float x, float y, float depth, bool flipX, bool flipY,
                     float rotation, const C2D_ImageTint* tint);
// Draws a frame's full rectangle (as the game defines it) squashed into the box at (left, top) of size
// w x h, as one flat color with the sprite's shape (the game's character shadows).
void animDrawSilhouette(const AnimSet* set, int variant, uint32_t frame, bool flipX, float left, float top, float w,
                        float h, float depth, u32 color);
// Draws one sheet piece covering [left, left + w) x [top, top + h), optionally mirrored in place.
void animDrawPiece(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY);
void animDrawPieceTinted(C3D_Tex* tex, const TanmPiece* pc, float left, float top, float depth, bool flipX, bool flipY,
                         const C2D_ImageTint* tint);
