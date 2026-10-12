// The game's Dialog as a cutscene's dialog cast plays it (Paris DialogSystem): its text laid out in lines no wider
// than its box's text width, a box of lines at a time, typed in a letter at a time and each box shown so long (the
// action's duration over the boxes); no box texture, arrow, choices nor controller. Pure C (tools/dialog_test checks
// the layout against the game's); text is in code points (the game's strings are UTF-16, these in its first plane).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DIALOG_MAX_TEXT  512
#define DIALOG_MAX_LINES 24

// Renderer.MeasureString's width of some code points, whole pixels
typedef int (*DialogMeasure)(void* ctx, const uint32_t* text, int count);

typedef struct {
	float    boxW, boxH, textOffsetX, textOffsetY, lineOffsetX, lineOffsetY, textSpeed;
	float    textWidth;
	int      linesPerBox;
	int      lineStart[DIALOG_MAX_LINES], lineLength[DIALOG_MAX_LINES], lineCount;
	uint32_t lines[DIALOG_MAX_TEXT]; // the lines' code points, one after another
	bool     done, initialized, waitForNext;
	float    waitForNextDuration, waitForNextTimer, delayLetter;
	int      currentLine, currentLetter, currentBlock;
} Dialog;

// Dialog.UpdateTextWidth (after its box, text offset or line offset change)
void dialogUpdateTextWidth(Dialog* d);
// Dialog.Init and Play(text, duration) (UTF-8)
void dialogPlay(Dialog* d, const char* text, float duration, DialogMeasure measure, void* ctx);
// Dialog.Tick
void dialogTick(Dialog* d, float dt);
// Dialog.GoToEndOfBlock: the box's lines all shown (as a menu's DialogControl shows its text)
void dialogGoToEndOfBlock(Dialog* d);
int dialogUtf8Decode(const char* s, uint32_t* out, int max);
void dialogUtf8Encode(const uint32_t* s, int n, char* out, int max);
