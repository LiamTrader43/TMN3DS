// Checks source/camera.c against camera traces recorded from the original game (TMNTExtract camera).
// Built and run on the PC:
//
//   gcc -O2 -std=c11 -I../../source -I../../include camera_test.c ../../source/camera.c ../../source/physics.c -o camera_test
//   camera_test <stage.stg> <trace.cam> [tolerance]
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "physics.h"
#include "stage_format.h"

static void* readAll(const char* path, size_t* size)
{
	FILE* f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "can't open %s\n", path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	void* data = malloc(*size);
	if (fread(data, 1, *size, f) != *size) {
		fprintf(stderr, "can't read %s\n", path);
		exit(2);
	}
	fclose(f);
	return data;
}

int main(int argc, char** argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: camera_test <stage.stg> <trace.cam> [tolerance]\n");
		return 2;
	}
	float tolerance = argc > 3 ? (float)atof(argv[3]) : 0.0f;

	size_t size;
	uint8_t* p = readAll(argv[1], &size);
	const TstgHeader* h = (const TstgHeader*)p;
	if (h->magic != TSTG_MAGIC || h->version != TSTG_VERSION) {
		fprintf(stderr, "%s: not a v%d stage\n", argv[1], TSTG_VERSION);
		return 2;
	}
	p += sizeof(*h);
	p += tstgSheetTables(h) + h->priorityCount * sizeof(TstgPriority) + h->animSetCount * 4;
	p += h->imageCount * sizeof(TstgImage) + h->pieceCount * sizeof(TanmPiece);
	p += h->spriteCount * sizeof(TstgSprite) + h->animCount * sizeof(TstgAnim) + h->objectCount * sizeof(TstgObject);
	static CollisionMap map;  // (the heightmaps are packed: read past them as source/stage.c does)
	p = (uint8_t*)physicsReadMap(&map, h->hmWidth, h->hmHeight, h->hmTileSize, p);
	const float* path = (const float*)p;

	uint8_t* trace = readAll(argv[2], &size);
	uint32_t magic, version;
	memcpy(&magic, trace, 4);
	memcpy(&version, trace + 4, 4);
	if (magic != 0x4D414354u || version != 2) {
		fprintf(stderr, "%s: not a v2 camera trace\n", argv[2]);
		return 2;
	}
	const float* t = (const float*)(trace + 8);
	float initX = t[0], initY = t[1], spawnX = t[2], spawnY = t[3], /* spawnZ = t[4], */ startFloor = t[5];
	float startX = t[6], startY = t[7];
	int32_t count;
	memcpy(&count, t + 8, 4);
	const float* s = t + 9;

	StageCamera cam;
	float mapW = (float)(h->hmWidth * h->hmTileSize), mapH = (float)(h->hmHeight * h->hmTileSize);
	cameraInit(&cam, path, h->pathCount, mapW, mapH, initX, initY);
	cameraStart(&cam, spawnX, spawnY, startFloor);
	int bad = 0;
	float worst = fmaxf(fabsf(cam.x - startX), fabsf(cam.y - startY));
	if (worst > tolerance) {
		printf("  start: game (%.4f, %.4f) ours (%.4f, %.4f)\n", startX, startY, cam.x, cam.y);
		bad++;
	}
	const float dt = 1.0f / 60.0f;
	for (int i = 0; i < count; i++, s += 6) {
		cameraUpdate(&cam, s[0], s[1], s[3], dt);
		float err = fmaxf(fabsf(cam.x - s[4]), fabsf(cam.y - s[5]));
		if (err > worst)
			worst = err;
		if (err > tolerance) {
			if (bad < 8)
				printf("  frame %d: body (%.3f, %.3f, %.3f) floor %.3f  game (%.4f, %.4f) ours (%.4f, %.4f)\n",
				       i, s[0], s[1], s[2], s[3], s[4], s[5], cam.x, cam.y);
			bad++;
		}
	}
	printf("%d/%d frames match (worst error %g)\n", count + 1 - bad, count + 1, worst);
	return bad ? 1 : 0;
}
