// Replays extracted/random/random.txt (recorded from the game's MersenneTwister by TMNTExtract `random`)
// against source/random.c and reports the first mismatch.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../../source/random.h"

static float f32(long long bits) { union { int32_t i; float f; } u = { .i = (int32_t)bits }; return u.f; }

int main(int argc, char** argv)
{
	FILE* f = fopen(argc > 1 ? argv[1] : "extracted/random/random.txt", "r");
	if (!f) { printf("no trace\n"); return 2; }
	char line[256];
	Random r;
	int n = 0, lineNo = 0;
	while (fgets(line, sizeof line, f)) {
		lineNo++;
		long long a, b, c, want, got;
		if (sscanf(line, "seed %lld", &a) == 1) { randomSeed(&r, (int)a); continue; }
		switch (line[0]) {
		case 'd': sscanf(line + 2, "%lld", &want); { double d = randomDouble(&r); memcpy(&got, &d, 8); } break;
		case 'i': sscanf(line + 2, "%lld %lld %lld", &a, &b, &want); got = randomInt(&r, (int)a, (int)b); break;
		case 'x': sscanf(line + 2, "%lld %lld %lld %lld", &a, &b, &c, &want); got = randomIntExclude(&r, (int)a, (int)b, (int)c); break;
		case 'f': { sscanf(line + 2, "%lld %lld %lld", &a, &b, &want); float v = randomFloat(&r, f32(a), f32(b)); int32_t i; memcpy(&i, &v, 4); got = i; } break;
		case 'n': sscanf(line + 2, "%lld", &want); got = randomNext(&r); break;
		default: continue;
		}
		n++;
		if (got != want) { printf("MISMATCH line %d: %s  got %lld\n", lineNo, line, got); return 1; }
	}
	printf("random: %d draws exact\n", n);
	return 0;
}
