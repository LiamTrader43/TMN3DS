#include "data.h"
#include "lz11.h"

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

void* dataReadFile(const char* rel, size_t* size)
{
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
	return data;
}

void* dataReadFileLinear(const char* rel, size_t* size)
{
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
	return data;
}

static bool gVideoMemory;
void dataUseVideoMemory(bool on) { gVideoMemory = on; }

// A .t3x as tex3ds writes the sheets (one 2D image, no mipmaps, LZ11) into `tex`, in video memory or not; false for
// anything else (Tex3DS's own import then) or if it doesn't fit
static bool loadT3x(const uint8_t* file, size_t size, C3D_Tex* tex, bool vram)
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
	if (ok && vram)
		C3D_TexLoadImage(tex, dst, GPU_TEXFACE_2D, 0);
	else if (ok)
		C3D_TexFlush(tex);
	if (vram && dst)
		linearFree(dst);
	if (!ok)
		C3D_TexDelete(tex);
	return ok;
}

bool dataLoadTexture(const char* rel, C3D_Tex* tex)
{
	// (the file read whole, then decoded from memory: tex3ds's stdio import reads it a little at a time, each read an
	// SD card access of its own)
	size_t size;
	void* file = dataReadFile(rel, &size);
	if (!file)
		return false;
	// (an Old 3DS: a stage's in video memory while there's room, beyond what a screen's render target takes, as the
	// stereoscopic 3D's second one would; else, and on a New 3DS, in the linear heap)
	bool vram = gVideoMemory && !dataIsNew3DS() && vramSpaceFree() > 768 * 1024;
	bool ok = loadT3x(file, size, tex, vram) || (vram && loadT3x(file, size, tex, false));
	if (!ok) {
		Tex3DS_Texture t3x = Tex3DS_TextureImport(file, size, tex, NULL, vram);
		if (!t3x && vram)
			t3x = Tex3DS_TextureImport(file, size, tex, NULL, false);
		if (t3x)
			Tex3DS_TextureFree(t3x);
		ok = t3x != NULL;
	}
	free(file);
	if (!ok)
		return false;
	C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
	return true;
}
