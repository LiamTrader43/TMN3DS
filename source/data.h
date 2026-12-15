// Access to the converted game data on the SD card.
#pragma once
#include <citro3d.h>
#include <stdbool.h>
#include <stddef.h>

// Data root on the SD card; converted game data is copied here by the player.
#define TMN_DATA_ROOT "sdmc:/3ds/TMN3DS/"

// The bottom screen's "Graphics memory free" line (the linear heap's free space), printed over its row of main.c's
// menu (the 11th) in place: the menu prints it, the front end's screens keep it current.
#define MEMORY_LINE_ROW 11
void dataPrintMemoryFree(void);

// The system's model (APT_CheckNew3DS, asked once): an Old 3DS gets a smaller heap (main.c) and a stage's textures in
// video memory while there's room (dataLoadTexture).
bool dataIsNew3DS(void);
// While on (a stage's own textures loading and playing, not the title card's or the menus' that come and go), an Old
// 3DS loads textures into video memory while there's room
void dataUseVideoMemory(bool on);

// A file's full path (rel: relative to TMN_DATA_ROOT)
void dataPath(const char* rel, char* out, size_t size);
// Reads a whole file (path relative to TMN_DATA_ROOT) into malloc'd memory (a file read ahead: handed over from there).
void* dataReadFile(const char* rel, size_t* size);
// Called before each file's read (dataReadFile, dataReadFileLinear; NULL: nothing): a load in the middle of play (a
// joining player's hero, picked) keeps the music's stream fed meanwhile
extern void (*gDataReadHook)(void);
// Reads a file now that dataReadFile will be asked for later (a room's stage sheets, read with its level: its switch
// then reads none from the SD card); false: not read (not there, or no room). dataPrefetchDrop frees any not asked for.
bool dataPrefetch(const char* rel);
void dataPrefetchDrop(void);
// ...into linear memory instead (free with linearFree): a block of megabytes the heap, a few in size and broken up by
// what came and went, may not have in one piece. *size: the file's (0: there's no such file).
void* dataReadFileLinear(const char* rel, size_t* size);
// Loads a .t3x (path relative to TMN_DATA_ROOT) with nearest filtering for pixel-perfect drawing.
bool dataLoadTexture(const char* rel, C3D_Tex* tex);
// ...and *top: an L8 sheet's highest texel value, the last of a palette's colors it draws through (255 for another
// format, or one it couldn't see). Between dataDecodeBegin and dataDecodeEnd, *top and the texture's data may only be
// there once the decoding's done: every frame's end and texture's deletion waits for that (dataDecodeFinish).
bool dataLoadTextureTop(const char* rel, C3D_Tex* tex, uint8_t* top);

// A load's textures decoded on a second thread while the next files are read (dataDecodeBegin .. dataDecodeEnd, which
// waits for the last of them); dataDecodeFinish waits for all those queued so far
void dataDecodeBegin(void);
void dataDecodeEnd(void);
void dataDecodeFinish(void);
