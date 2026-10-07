#pragma once
#include <stdint.h>

// The game's random number generator: Paris.MersenneTwister (MT19937) behind ParisMath's helpers. The game keeps
// one global instance (ParisMath._random) shared by AI, sound variant picks and effects, so every draw has to be
// made in the same order as the game to stay 1:1.

typedef struct {
	uint32_t mt[624];
	int      mti;
} Random;

void randomSeed(Random* r, int seed);   // new MersenneTwister(seed)
uint32_t randomU32(Random* r);          // genrand_int32
double randomDouble(Random* r);         // NextDouble: [0, 1)
int randomNext(Random* r);              // Next(): [0, int.MaxValue)
int randomNextRange(Random* r, int minInclusive, int maxExclusive); // Next(min, max)

// ParisMath helpers.
int randomInt(Random* r, int start, int end);                   // GetRandom(int, int): inclusive
int randomIntExclude(Random* r, int start, int end, int exclude); // GetRandomExclude
float randomFloat(Random* r, float start, float end);           // GetRandom(float, float)

// The game's global generator (ParisMath._random).
extern Random gRandom;
