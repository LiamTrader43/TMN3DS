#include "random.h"

Random gRandom = { .mti = 625 };

static void initGenrand(Random* r, uint32_t s)
{
	r->mt[0] = s;
	for (r->mti = 1; r->mti < 624; r->mti++)
		r->mt[r->mti] = 1812433253u * (r->mt[r->mti - 1] ^ (r->mt[r->mti - 1] >> 30)) + (uint32_t)r->mti;
}

void randomSeed(Random* r, int seed)
{
	initGenrand(r, (uint32_t)seed);
}

uint32_t randomU32(Random* r)
{
	static const uint32_t mag01[2] = { 0u, 0x9908B0DFu };
	uint32_t y;
	if (r->mti >= 624) {
		if (r->mti == 625)
			initGenrand(r, 5489u);
		int i;
		for (i = 0; i < 227; i++) {
			y = (r->mt[i] & 0x80000000u) | (r->mt[i + 1] & 0x7FFFFFFFu);
			r->mt[i] = r->mt[i + 397] ^ (y >> 1) ^ mag01[y & 1];
		}
		for (; i < 623; i++) {
			y = (r->mt[i] & 0x80000000u) | (r->mt[i + 1] & 0x7FFFFFFFu);
			r->mt[i] = r->mt[i - 227] ^ (y >> 1) ^ mag01[y & 1];
		}
		y = (r->mt[623] & 0x80000000u) | (r->mt[0] & 0x7FFFFFFFu);
		r->mt[623] = r->mt[396] ^ (y >> 1) ^ mag01[y & 1];
		r->mti = 0;
	}
	y = r->mt[r->mti++];
	y ^= y >> 11;
	y ^= (y << 7) & 0x9D2C5680u;
	y ^= (y << 15) & 0xEFC60000u;
	return y ^ (y >> 18);
}

double randomDouble(Random* r)
{
	return (double)randomU32(r) * 2.3283064365386963E-10;
}

int randomNext(Random* r)
{
	for (;;) {
		int n = (int)(randomU32(r) >> 1);
		if (n != 0x7FFFFFFF)
			return n;
	}
}

int randomNextRange(Random* r, int minInclusive, int maxExclusive)
{
	if (maxExclusive == 0x7FFFFFFF && minInclusive == 0)
		return randomNext(r);
	return (int)(randomDouble(r) * (double)(maxExclusive - minInclusive)) + minInclusive;
}

int randomInt(Random* r, int start, int end)
{
	if (start > end) {
		int t = start;
		start = end;
		end = t;
	}
	return randomNextRange(r, start, end + 1);
}

int randomIntExclude(Random* r, int start, int end, int exclude)
{
	if (start > end) {
		int t = start;
		start = end;
		end = t;
	}
	if (exclude < start || exclude > end)
		return randomNextRange(r, start, end);
	if (exclude == start && exclude == end)
		return exclude;
	int below = exclude - start, above = end - exclude;
	int n = randomNextRange(r, 0, below + above);
	return n < below ? start + n : start + 1 + n;
}

float randomFloat(Random* r, float start, float end)
{
	if (start > end) {
		float t = start;
		start = end;
		end = t;
	}
	return (float)randomDouble(r) * (end - start) + start;
}
