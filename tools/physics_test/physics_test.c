// Checks source/physics.c against body physics traces recorded from the original game
// (TMNTExtract physics). Built and run on the PC:
//
//   gcc -O2 -std=c11 -I../../source -I../../include physics_test.c ../../source/physics.c -o physics_test
//   physics_test <stage.stg> <trace.phy> [tolerance]
//
// Prints mismatching samples and exits non-zero if any sample differs by more than the tolerance.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "physics.h"
#include "stage_format.h"

// Leonardo's actor template, which the traces were recorded with.
#define CAMERA_MARGIN_X 20
#define CAMERA_MARGIN_Y 0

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

static CollisionMap loadMap(const char* path)
{
	size_t size;
	uint8_t* p = readAll(path, &size);
	const TstgHeader* h = (const TstgHeader*)p;
	if (h->magic != TSTG_MAGIC || h->version != TSTG_VERSION) {
		fprintf(stderr, "%s: not a v%d stage\n", path, TSTG_VERSION);
		exit(2);
	}
	p += sizeof(*h);
	p += h->sheetCount * 4 + h->priorityCount * sizeof(TstgPriority) + h->animSetCount * 4;
	p += h->imageCount * sizeof(TstgImage) + h->pieceCount * sizeof(TanmPiece);
	p += h->spriteCount * sizeof(TstgSprite) + h->animCount * sizeof(TstgAnim) + h->objectCount * sizeof(TstgObject);
	size_t cells = (size_t)h->hmWidth * h->hmHeight;
	CollisionMap m = { .width = h->hmWidth, .height = h->hmHeight, .tileSize = h->hmTileSize };
	m.heights = (const int16_t*)p;           p += cells * 2;
	m.flags = (const uint16_t*)p;            p += cells * 2;
	m.pitHeights = (const int16_t*)p;        p += cells * 2;
	m.tileMasks = (const uint16_t*)p;        p += cells * 2;
	m.tileMasksFlipped = (const uint16_t*)p;
	return m;
}

int main(int argc, char** argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: physics_test <stage.stg> <trace.phy> [tolerance]\n");
		return 2;
	}
	float tolerance = argc > 3 ? (float)atof(argv[3]) : 0.0f;
	CollisionMap map = loadMap(argv[1]);
	size_t size;
	uint8_t* trace = readAll(argv[2], &size);
	uint32_t magic, version;
	int32_t count;
	memcpy(&magic, trace, 4);
	memcpy(&version, trace + 4, 4);
	memcpy(&count, trace + 8, 4);
	if (magic != 0x59485054u || version != 2) {
		fprintf(stderr, "%s: not a v2 trace\n", argv[2]);
		return 2;
	}
	const float* s = (const float*)(trace + 12);
	BodyBox box = { -8, -8, 16, 16 };
	int bad = 0;
	float worst = 0;
	for (int i = 0; i < count; i++, s += 15) {
		Vec3 before = { s[0], s[1], s[2] }, displaced = { s[3], s[4], s[5] };
		CameraBounds cam = { .x = (int)s[6], .y = (int)s[7], .w = (int)s[8], .h = (int)s[9],
		                     .marginX = CAMERA_MARGIN_X, .marginY = CAMERA_MARGIN_Y };
		float floorZ = s[10];
		Vec3 want = { s[11], s[12], s[13] };
		float wantFloor = s[14];
		// (The trace's owner object is moved along with the body before camera collision.)
		Vec3 got = physicsStepBody(&map, box, before, displaced, displaced.z, &cam, &floorZ, NULL);
		float err = fmaxf(fmaxf(fabsf(got.x - want.x), fabsf(got.y - want.y)),
		                  fmaxf(fabsf(got.z - want.z), fabsf(floorZ - wantFloor)));
		if (err > worst)
			worst = err;
		if (err > tolerance) {
			if (bad < 8)
				printf("  sample %d: before (%.4f, %.4f, %.4f) displaced (%.4f, %.4f, %.4f) camera (%d, %d)\n"
				       "    game (%.4f, %.4f, %.4f) floor %.4f\n    ours (%.4f, %.4f, %.4f) floor %.4f\n",
				       i, before.x, before.y, before.z, displaced.x, displaced.y, displaced.z, cam.x, cam.y,
				       want.x, want.y, want.z, wantFloor, got.x, got.y, got.z, floorZ);
			bad++;
		}
	}
	printf("%d/%d samples match (worst error %g)\n", count - bad, count, worst);
	return bad ? 1 : 0;
}
