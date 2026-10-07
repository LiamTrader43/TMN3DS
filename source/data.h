// Access to the converted game data on the SD card.
#pragma once
#include <citro3d.h>
#include <stdbool.h>
#include <stddef.h>

// Data root on the SD card; converted game data is copied here by the player.
#define TMN_DATA_ROOT "sdmc:/3ds/TMN3DS/"

// Reads a whole file (path relative to TMN_DATA_ROOT) into malloc'd memory.
void* dataReadFile(const char* rel, size_t* size);
// Loads a .t3x (path relative to TMN_DATA_ROOT) with nearest filtering for pixel-perfect drawing.
bool dataLoadTexture(const char* rel, C3D_Tex* tex);
