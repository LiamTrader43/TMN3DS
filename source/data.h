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

// The system's model (APT_CheckNew3DS, asked once): an Old 3DS gets the port's memory cuts (main.c's heap, no opening
// video).
bool dataIsNew3DS(void);

// Reads a whole file (path relative to TMN_DATA_ROOT) into malloc'd memory.
void* dataReadFile(const char* rel, size_t* size);
// Loads a .t3x (path relative to TMN_DATA_ROOT) with nearest filtering for pixel-perfect drawing.
bool dataLoadTexture(const char* rel, C3D_Tex* tex);
