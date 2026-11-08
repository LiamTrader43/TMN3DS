#include "data.h"
#include "lz11.h"

#include <arm_acle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include <tex3ds.h>

void dataPrintMemoryFree(void)
{
	printf("\x1b[%d;1HGraphics memory free: %.1f MB\x1b[K", MEMORY_LINE_ROW, linearSpaceFree() / 1048576.0f);
	fflush(stdout);
}

bool dataIsNew3DS(void)
{
	static int known = -1;
	if (known < 0) {
		bool isNew = false;
		known = R_SUCCEEDED(APT_CheckNew3DS(&isNew)) && isNew;
	}
	return known != 0;
}

void dataPath(const char* rel, char* out, size_t size) { snprintf(out, size, TMN_DATA_ROOT "%s", rel); }

#ifdef SURVIVAL_TEST
#include "playlog.h"
bool gDataLogReads; // (the test build: each file read noted in the playtest log while it's set)

static void logRead(const char* rel, long len, u64 start)
{
	if (gDataLogReads)
		playlogNote("read %s: %ld bytes, %.2f ms", rel, len, (double)(svcGetSystemTick() - start) / (SYSCLOCK_ARM11 / 1000.0));
}
#define LOG_READ_START u64 readStart = svcGetSystemTick()
#define LOG_READ(rel, len) logRead(rel, len, readStart)
#else
#define LOG_READ_START
#define LOG_READ(rel, len)
#endif

void* dataReadFile(const char* rel, size_t* size)
{
	LOG_READ_START;
	char path[256];
	dataPath(rel, path, sizeof(path));
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* data = malloc(len);
	if (data && fread(data, 1, len, f) != (size_t)len) {
		free(data);
		data = NULL;
	}
	fclose(f);
	if (size)
		*size = len;
	LOG_READ(rel, len);
	return data;
}

void* dataReadFileLinear(const char* rel, size_t* size)
{
	LOG_READ_START;
	char path[256];
	dataPath(rel, path, sizeof(path));
	if (size)
		*size = 0;
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* data = len > 0 ? linearAlloc((size_t)len) : NULL;
	if (data && fread(data, 1, (size_t)len, f) != (size_t)len) {
		linearFree(data);
		data = NULL;
	}
	fclose(f);
	if (size)
		*size = len > 0 ? (size_t)len : 0;
	LOG_READ(rel, len);
	return data;
}

static bool gVideoMemory;
void dataUseVideoMemory(bool on) { gVideoMemory = on; }

// The highest texel value of L8 data (four texels a word, eight words at a time, looked at one by one only where one
// is above the highest so far); 255 if its size isn't a whole number of eight words
static uint8_t highestIndex(const void* data, size_t size)
{
	size_t words = size / 4;
	if (words % 8 || (size & 3))
		return 255;
	const uint32_t* w = data;
	uint32_t top = 0, spread = 0; // (spread: top in each byte)
	for (size_t i = 0; i < words && top < 255; i += 8) {
		uint32_t over = 0;
#pragma GCC unroll 8
		for (int k = 0; k < 8; k++)
			over |= __uqsub8(w[i + k], spread);
		if (!over)
			continue;
		for (int k = 0; k < 32; k++) {
			uint32_t v = w[i + k / 4] >> (k % 4 * 8) & 0xFF;
			top = v > top ? v : top;
		}
		spread = top * 0x01010101u;
	}
	return (uint8_t)top;
}

// A .t3x as tex3ds writes the sheets (one 2D image, no mipmaps, LZ11) into `tex`, in video memory or not; false for
// anything else (Tex3DS's own import then) or if it doesn't fit
static bool loadT3x(const uint8_t* file, size_t size, C3D_Tex* tex, bool vram, uint8_t* top)
{
	if (size < 5)
		return false;
	size_t head = 5 + (size_t)(file[0] | file[1] << 8) * 12; // (Tex3DS_Header, its subtextures)
	if ((file[2] & 0xC0) || file[4] != 0 || size < head + 4 || file[head] != 0x11)
		return false;
	size_t outSize = file[head + 1] | file[head + 2] << 8 | (size_t)file[head + 3] << 16;
	C3D_TexInitParams p = { .width = (u16)(1 << ((file[2] & 7) + 3)), .height = (u16)(1 << (((file[2] >> 3) & 7) + 3)),
	                        .maxLevel = 0, .format = (GPU_TEXCOLOR)file[3], .type = GPU_TEX_2D, .onVram = vram };
	if (!outSize || !C3D_TexInitWithParams(tex, NULL, p))
		return false;
	if (tex->size != outSize) {
		C3D_TexDelete(tex);
		return false;
	}
	uint8_t* dst = vram ? linearAlloc(outSize) : tex->data;
	bool ok = dst && lz11Decode(file + head + 4, size - head - 4, dst, outSize);
	if (ok && top && tex->fmt == GPU_L8) // (read while it's in the linear heap: in video memory it couldn't be)
		*top = highestIndex(dst, outSize);
	if (ok && vram) { // (its copy into video memory is the GPU's: the decoded data out of the CPU's cache first)
		GSPGPU_FlushDataCache(dst, outSize);
		C3D_TexLoadImage(tex, dst, GPU_TEXFACE_2D, 0);
	} else if (ok)
		C3D_TexFlush(tex);
	if (vram && dst)
		linearFree(dst);
	if (!ok)
		C3D_TexDelete(tex);
	return ok;
}

bool dataLoadTexture(const char* rel, C3D_Tex* tex) { return dataLoadTextureTop(rel, tex, NULL); }

bool dataLoadTextureTop(const char* rel, C3D_Tex* tex, uint8_t* top)
{
	if (top)
		*top = 255;
	// (the file read whole, then decoded from memory: tex3ds's stdio import reads it a little at a time, each read an
	// SD card access of its own)
	size_t size;
	void* file = dataReadFile(rel, &size);
	if (!file)
		return false;
	// (an Old 3DS: a stage's in video memory while there's room, beyond what a screen's render target takes, as the
	// stereoscopic 3D's second one would; else, and on a New 3DS, in the linear heap)
	bool vram = gVideoMemory && !dataIsNew3DS() && vramSpaceFree() > 768 * 1024;
	bool ok = loadT3x(file, size, tex, vram, top) || (vram && loadT3x(file, size, tex, false, top));
	if (!ok) {
		Tex3DS_Texture t3x = Tex3DS_TextureImport(file, size, tex, NULL, vram);
		if (!t3x && vram)
			t3x = Tex3DS_TextureImport(file, size, tex, NULL, false);
		if (t3x)
			Tex3DS_TextureFree(t3x);
		ok = t3x != NULL;
		uintptr_t at = (uintptr_t)tex->data;
		if (ok && top && tex->fmt == GPU_L8 && !(at >= OS_VRAM_VADDR && at < OS_VRAM_VADDR + OS_VRAM_SIZE))
			*top = highestIndex(tex->data, tex->size);
	}
	free(file);
	if (!ok)
		return false;
	C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
	return true;
}
