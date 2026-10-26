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

void* dataReadFile(const char* rel, size_t* size)
{
	char path[256];
	snprintf(path, sizeof(path), TMN_DATA_ROOT "%s", rel);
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

bool dataLoadTexture(const char* rel, C3D_Tex* tex)
{
	char path[256];
	snprintf(path, sizeof(path), TMN_DATA_ROOT "%s", rel);
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, tex, NULL, false);
	fclose(f);
	if (!t3x)
		return false;
	Tex3DS_TextureFree(t3x);
	C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
	return true;
}
