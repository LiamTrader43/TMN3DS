// The opening video's file (video/<name>.etc, tools/pack_video.py): this header, then frameCount frames of frameBytes
// each: a frame's width x height as the GPU keeps an ETC1 texture, height / 8 rows of width / 8 8x8 tiles (each four
// 4x4 ETC1 blocks of 8 bytes, in the tile's Z order), the top row first. Each row is the start of a wider texture's
// tile row (its width the next power of two): copied row by row, a frame is that texture's top.
#pragma once
#include <stdint.h>

#define VIDEO_MAGIC   0x43544554 // "TETC"
#define VIDEO_VERSION 1

typedef struct {
	uint32_t magic;
	uint16_t version;
	uint16_t width, height, fps;
	uint32_t frameCount;
	uint32_t frameBytes; // (width / 8) * (height / 8) * 32
	uint32_t reserved[3];
} VideoHeader;

_Static_assert(sizeof(VideoHeader) == 32, "VideoHeader layout");
