#include "data.h"

#include <stdio.h>
#include <stdlib.h>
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

bool dataLoadTexture(const char* rel, C3D_Tex* tex)
{
	char path[256];
	dataPath(rel, path, sizeof(path));
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	// (an Old 3DS: a stage's in video memory while there's room, beyond what a screen's render target takes, as the
	// stereoscopic 3D's second one would; else, and on a New 3DS, in the linear heap)
	bool vram = gVideoMemory && !dataIsNew3DS() && vramSpaceFree() > 768 * 1024;
	Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, tex, NULL, vram);
	if (!t3x && vram) {
		fseek(f, 0, SEEK_SET);
		t3x = Tex3DS_TextureImportStdio(f, tex, NULL, false);
	}
	fclose(f);
	if (!t3x)
		return false;
	Tex3DS_TextureFree(t3x);
	C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
	return true;
}
