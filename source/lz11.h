// LZ11 (the GBA BIOS's LZ77 variant: tex3ds's compression, and the level files' from tools/lz11.py), decoded.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A stream's decoded size from its header (0x11, 24 bits; 0 and 32 bits after for 16 MB or more), *head its length;
// 0 if it isn't one
size_t lz11Size(const uint8_t* in, size_t inSize, size_t* head);
// The stream after the header into `out` (outSize bytes); false if it's broken
bool lz11Decode(const uint8_t* in, size_t inSize, uint8_t* out, size_t outSize);
