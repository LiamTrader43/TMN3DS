// Checks source/player.c (with physics.c, camera.c and animdata.c) against player traces recorded from
// the original game (TMNTExtract player): the same scripted input must give the same movement, states,
// animation frames, collisions and camera, frame by frame. Built and run on the PC by run_all.sh.
//
//   player_test <stage.stg> <characters.bin> <character> <romfsDir> <trace.ply> [-v]
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "animdata.h"
#include "camera.h"
#include "physics.h"
#include "player.h"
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

// Trace columns. Version 2 traces stop at C_VISIBLE; version 3 adds all buttons and the attack phase.
enum {
	C_ANALOG = 0, C_DIGITAL = 2, C_ANALOG_PRESSED = 4, C_DIGITAL_PRESSED = 6, C_JUMP_HELD = 8, C_JUMP_PRESSED = 9,
	C_POS = 10, C_SPEED = 13, C_FLOOR = 16, C_STATE = 17, C_ANIM = 18, C_FRAME = 19, C_FLIP = 20, C_CAMERA = 21,
	C_PLAYFIELD = 23, C_CAMERA_COLLISION = 26, C_IDLE_TIMER = 28, C_DROPPING_IN = 29, C_VISIBLE = 30,
	C_V2_COUNT = 31, C_BUTTONS_HELD = 31, C_BUTTONS_PRESSED = 32, C_ATTACK_STATE = 33, C_COUNT = 34,
};

static const char* const kColumnNames[C_COUNT] = {
	"analog.x", "analog.y", "digital.x", "digital.y", "analogPressed.x", "analogPressed.y", "digitalPressed.x",
	"digitalPressed.y", "jumpHeld", "jumpPressed", "pos.x", "pos.y", "pos.z", "speed.x", "speed.y", "speed.z",
	"floorHeight", "state", "anim", "frame", "flipped", "camera.x", "camera.y", "playfield.x", "playfield.y",
	"playfield.z", "cameraCollision.x", "cameraCollision.y", "idleWaitTimer", "spawnDroppingIn", "visible",
	"buttonsHeld", "buttonsPressed", "attackState",
};

// The idle variations are random; the test takes the game's values from the trace instead.
static bool gRandomUsed;
static float traceRandom(void* ctx, float min, float max)
{
	(void)ctx;
	(void)max;
	gRandomUsed = true;
	return min;
}

int main(int argc, char** argv)
{
	if (argc < 6) {
		fprintf(stderr, "usage: player_test <stage.stg> <characters.bin> <character> <romfsDir> <trace.ply> [-v]\n");
		return 2;
	}
	bool verbose = argc > 6 && strcmp(argv[6], "-v") == 0;

	// Stage: collision map, camera path and the camera's stored position.
	size_t size;
	uint8_t* stg = readAll(argv[1], &size);
	const TstgHeader* h = (const TstgHeader*)stg;
	if (h->magic != TSTG_MAGIC || h->version != TSTG_VERSION) {
		fprintf(stderr, "%s: not a v%d stage\n", argv[1], TSTG_VERSION);
		return 2;
	}
	uint8_t* p = stg + sizeof(*h);
	p += h->sheetCount * 4 + h->priorityCount * sizeof(TstgPriority) + h->animSetCount * 4;
	p += h->imageCount * sizeof(TstgImage) + h->pieceCount * sizeof(TanmPiece);
	p += h->spriteCount * sizeof(TstgSprite) + h->animCount * sizeof(TstgAnim);
	const TstgObject* objects = (const TstgObject*)p;
	p += h->objectCount * sizeof(TstgObject);
	size_t cells = (size_t)h->hmWidth * h->hmHeight;
	CollisionMap map = { .width = h->hmWidth, .height = h->hmHeight, .tileSize = h->hmTileSize };
	map.heights = (const int16_t*)p;          p += cells * 2;
	map.flags = (const uint16_t*)p;           p += cells * 2;
	map.pitHeights = (const int16_t*)p;       p += cells * 2;
	map.tileMasks = (const uint16_t*)p;       p += cells * 2;
	map.tileMasksFlipped = (const uint16_t*)p; p += cells * 2;
	const float* path = (const float*)p;
	const char* strings = (const char*)(p + h->pathCount * 8);
	float camX = 0, camY = 0;
	for (uint32_t i = 0; i < h->objectCount; i++) {
		if (strcmp(strings + objects[i].type, "BeatEmUpCamera") == 0) {
			camX = objects[i].x;
			camY = objects[i].y;
			break;
		}
	}

	// Character
	uint8_t* chars = readAll(argv[2], &size);
	const TchrHeader* ch = (const TchrHeader*)chars;
	if (ch->magic != TCHR_MAGIC || ch->version != TCHR_VERSION) {
		fprintf(stderr, "%s: not a v%d characters file\n", argv[2], TCHR_VERSION);
		return 2;
	}
	const TchrCharacter* chr = NULL;
	for (int i = 0; i < ch->count; i++)
		if (strcmp(((const TchrCharacter*)(ch + 1))[i].name, argv[3]) == 0)
			chr = &((const TchrCharacter*)(ch + 1))[i];
	if (!chr) {
		fprintf(stderr, "no character %s\n", argv[3]);
		return 2;
	}
	char anmPath[512];
	snprintf(anmPath, sizeof(anmPath), "%s/%s", argv[4], chr->animSet);
	void* blob = readAll(anmPath, &size);
	AnimSet set;
	if (!animDataParse(&set, blob, size)) {
		fprintf(stderr, "%s: bad animation set\n", anmPath);
		return 2;
	}

	// Trace
	uint8_t* trace = readAll(argv[5], &size);
	uint32_t magic, version, rows, cols;
	float spawn[3];
	memcpy(&magic, trace, 4);
	memcpy(&version, trace + 4, 4);
	memcpy(spawn, trace + 8, 12);
	memcpy(&rows, trace + 20, 4);
	memcpy(&cols, trace + 24, 4);
	if (magic != 0x594C5054u || !((version == 2 && cols == C_V2_COUNT) || (version == 3 && cols == C_COUNT))) {
		fprintf(stderr, "%s: not a v2/v3 player trace\n", argv[5]);
		return 2;
	}
	const float* t = (const float*)(trace + 28);

	// The game's attack list
	char atkPath[512];
	snprintf(atkPath, sizeof(atkPath), "%s/attacks.bin", argv[4]);
	uint8_t* atk = readAll(atkPath, &size);
	AttackList attacks = { (const AttackStats*)(atk + 12), (int)((const uint32_t*)atk)[2] };

	static Player pl;
	static Scene scene;
	StageCamera cam;
	cameraInit(&cam, path, h->pathCount, (float)(h->hmWidth * h->hmTileSize), (float)(h->hmHeight * h->hmTileSize),
	           camX, camY);
	sceneInit(&scene, &cam, &map, &attacks);
	playerInit(&pl, chr, &ch->settings, &set, &attacks, &scene, traceRandom, NULL);
	gRandomUsed = false;
	playerSpawn(&pl, spawn[0], spawn[1], spawn[2], false);
	cameraStart(&cam, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.floorHeight);

	const float dt = 1.0f / 60.0f;
	int bad = 0, firstBad = -1;
	int badByColumn[C_COUNT] = { 0 };
	for (uint32_t f = 0; f < rows; f++) {
		const float* r = t + (size_t)f * cols;
		PlayerInput in = {
			.analogX = r[C_ANALOG], .analogY = r[C_ANALOG + 1],
			.digitalX = r[C_DIGITAL], .digitalY = r[C_DIGITAL + 1],
			.analogPressedX = r[C_ANALOG_PRESSED], .analogPressedY = r[C_ANALOG_PRESSED + 1],
			.digitalPressedX = r[C_DIGITAL_PRESSED], .digitalPressedY = r[C_DIGITAL_PRESSED + 1],
		};
		if (version >= 3) {
			in.held = (uint8_t)r[C_BUTTONS_HELD];
			in.pressed = (uint8_t)r[C_BUTTONS_PRESSED];
		} else {
			in.held = r[C_JUMP_HELD] != 0 ? PLAYER_BUTTON_JUMP : 0;
			in.pressed = r[C_JUMP_PRESSED] != 0 ? PLAYER_BUTTON_JUMP : 0;
		}
		playerUpdate(&pl, &in, dt);
		cameraUpdate(&cam, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.floorHeight, dt);
		if (gRandomUsed) {
			pl.idleWaitTimer = r[C_IDLE_TIMER];
			gRandomUsed = false;
		}

		float ours[C_COUNT] = { 0 };
		ours[C_POS] = pl.c.obj.pos.x, ours[C_POS + 1] = pl.c.obj.pos.y, ours[C_POS + 2] = pl.c.obj.pos.z;
		ours[C_SPEED] = pl.c.speed.x, ours[C_SPEED + 1] = pl.c.speed.y, ours[C_SPEED + 2] = pl.c.speed.z;
		ours[C_FLOOR] = pl.c.floorHeight;
		ours[C_STATE] = pl.c.state;
		ours[C_ANIM] = (float)pl.c.anim.anim;
		ours[C_FRAME] = (float)pl.c.anim.frame;
		ours[C_FLIP] = pl.c.obj.flipped;
		ours[C_CAMERA] = cam.x, ours[C_CAMERA + 1] = cam.y;
		ours[C_PLAYFIELD] = pl.c.col.correction.x, ours[C_PLAYFIELD + 1] = pl.c.col.correction.y;
		ours[C_PLAYFIELD + 2] = pl.c.col.correction.z;
		ours[C_CAMERA_COLLISION] = pl.c.col.camera.x, ours[C_CAMERA_COLLISION + 1] = pl.c.col.camera.y;
		ours[C_IDLE_TIMER] = pl.idleWaitTimer;
		ours[C_DROPPING_IN] = pl.spawnDroppingIn;
		ours[C_VISIBLE] = pl.c.obj.visibleOnScreen;
		if (cols > C_ATTACK_STATE) {
			ours[C_BUTTONS_HELD] = r[C_BUTTONS_HELD];
			ours[C_BUTTONS_PRESSED] = r[C_BUTTONS_PRESSED];
			ours[C_ATTACK_STATE] = (float)pl.c.attackState;
		}

		bool rowBad = false;
		for (int c = C_POS; c < (int)cols; c++) {
			// The idle timer only matters while idle; the game leaves it alone otherwise, as do we.
			if (ours[c] != r[c] && !(c == C_IDLE_TIMER && r[C_STATE] != PLAYER_STATE_IDLE)) {
				badByColumn[c]++;
				if (!rowBad && (verbose || firstBad < 0)) {
					printf("  frame %u: %s game %.6g ours %.6g  (state game %s ours %s, anim game %d:%d ours %s:%d)\n",
					       f, kColumnNames[c], r[c], ours[c], playerStateName((int)r[C_STATE]),
					       playerStateName(pl.c.state), (int)r[C_ANIM], (int)r[C_FRAME], animatorName(&pl.c.anim),
					       pl.c.anim.frame);
				}
				rowBad = true;
			}
		}
		if (rowBad) {
			if (firstBad < 0)
				firstBad = (int)f;
			bad++;
			if (!verbose && bad == 1) {
				// Show the frames leading up to the first mismatch.
				for (uint32_t g = f >= 3 ? f - 3 : 0; g <= f; g++) {
					const float* q = t + (size_t)g * cols;
					printf("    game f%u in (%g,%g)+(%g,%g) b%d/%d %s %d:%d pos (%.4f, %.4f, %.4f) spd (%.4f, %.4f, %.4f) pf (%g,%g,%g) cc (%g,%g)\n",
					       g, q[0], q[1], q[2], q[3], cols > C_BUTTONS_HELD ? (int)q[C_BUTTONS_HELD] : (int)q[8], cols > C_BUTTONS_HELD ? (int)q[C_BUTTONS_PRESSED] : (int)q[9], playerStateName((int)q[C_STATE]),
					       (int)q[C_ANIM], (int)q[C_FRAME], q[C_POS], q[C_POS + 1], q[C_POS + 2], q[C_SPEED],
					       q[C_SPEED + 1], q[C_SPEED + 2], q[C_PLAYFIELD], q[C_PLAYFIELD + 1], q[C_PLAYFIELD + 2],
					       q[C_CAMERA_COLLISION], q[C_CAMERA_COLLISION + 1]);
				}
				printf("    ours f%u %s %s:%d pos (%.4f, %.4f, %.4f) spd (%.4f, %.4f, %.4f) pf (%g,%g,%g) cc (%g,%g)\n", f,
				       playerStateName(pl.c.state), animatorName(&pl.c.anim), pl.c.anim.frame, pl.c.obj.pos.x, pl.c.obj.pos.y, pl.c.obj.pos.z,
				       pl.c.speed.x, pl.c.speed.y, pl.c.speed.z, pl.c.col.correction.x, pl.c.col.correction.y,
				       pl.c.col.correction.z, pl.c.col.camera.x, pl.c.col.camera.y);
			}
		}
	}
	if (bad) {
		printf("  mismatched columns:");
		for (int c = C_POS; c < (int)cols; c++)
			if (badByColumn[c])
				printf(" %s(%d)", kColumnNames[c], badByColumn[c]);
		printf("\n");
		printf("FAIL: %d of %u frames differ, first at frame %d\n", bad, rows, firstBad);
		return 1;
	}
	printf("ok: %u frames exact\n", rows);
	return 0;
}
