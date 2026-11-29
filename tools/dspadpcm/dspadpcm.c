// DSP-ADPCM encoder (the 3DS DSP's native compressed format, as Nintendo's GameCube "DSPADPCM"): 14 samples per
// 8-byte frame, each frame a header byte (predictor index << 4 | scale) and 14 signed 4-bit residuals, decoded as
//   sample = clamp16((((nibble << scale) << 11) + 1024 + coef[2p] * hist1 + coef[2p+1] * hist2) >> 11)
// with 8 predictor pairs (4.11 fixed point) per sound.
//
//   dspadpcm [-a] [-c coefs.bin] [-h hist1 hist2] <in.raw> <out.bin>
// in: mono signed 16-bit little-endian PCM. out: i16 coefs[16], then the frames.
//   -a          only find the predictor pairs (out: just the coefs)
//   -c file     use these predictor pairs (a file starting with 16 i16 coefs) instead of finding them
//   -h h1 h2    the decoder's history before the first sample (a loop's start: its end's last two samples)
//
// The 8 predictor pairs are clustered on the frames' prediction error; each frame then takes the pair and scale
// that decode closest to it (squared error).
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME 14

static int16_t clamp16(int v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

// Each frame's second-order prediction statistics (from the source with its own history): the sums the squared
// prediction error of any predictor (a1, a2) follows from.
typedef struct {
	double r00, r01, r02, r11, r12, r22;
} FrameStats;

static int frameStats(const int16_t* s, int n, FrameStats* st)
{
	int frames = (n + FRAME - 1) / FRAME, count = 0;
	for (int f = 0; f < frames; f++) {
		FrameStats a = { 0 };
		for (int i = 0; i < FRAME; i++) {
			int k = f * FRAME + i;
			if (k >= n)
				break;
			double x = s[k], h1 = k >= 1 ? s[k - 1] : 0, h2 = k >= 2 ? s[k - 2] : 0;
			a.r00 += x * x;
			a.r01 += x * h1;
			a.r02 += x * h2;
			a.r11 += h1 * h1;
			a.r12 += h1 * h2;
			a.r22 += h2 * h2;
		}
		if (a.r00 >= 1)
			st[count++] = a;
	}
	return count;
}

static double predError(const FrameStats* a, double a1, double a2)
{
	return a->r00 - 2 * a1 * a->r01 - 2 * a2 * a->r02 + a1 * a1 * a->r11 + 2 * a1 * a2 * a->r12 + a2 * a2 * a->r22;
}

// The 8 predictor pairs: Lloyd iterations on the real objective (each frame to the pair that predicts it best,
// each pair the least-squares predictor of its frames together); pair 0 stays (0, 0).
static void clusterCoefs(const FrameStats* st, int count, int16_t coefs[16])
{
	double c[8][2] = { { 0, 0 }, { 1, 0 }, { 2, -1 }, { 1.6, -0.75 }, { 1.85, -0.9 }, { 0.5, 0 }, { 1.2, -0.4 }, { 1.95, -0.98 } };
	for (int it = 0; it < 40 && count > 0; it++) {
		FrameStats sum[8] = { { 0 } };
		int used[8] = { 0 };
		for (int i = 0; i < count; i++) {
			int best = 0;
			double be = 1e300;
			for (int k = 0; k < 8; k++) {
				double e = predError(&st[i], c[k][0], c[k][1]);
				if (e < be) {
					be = e;
					best = k;
				}
			}
			FrameStats* t = &sum[best];
			t->r01 += st[i].r01;
			t->r02 += st[i].r02;
			t->r11 += st[i].r11;
			t->r12 += st[i].r12;
			t->r22 += st[i].r22;
			used[best]++;
		}
		for (int k = 1; k < 8; k++) {
			if (!used[k])
				continue;
			const FrameStats* t = &sum[k];
			double det = t->r11 * t->r22 - t->r12 * t->r12;
			if (fabs(det) <= 1e-9 * (t->r11 * t->r22 + 1))
				continue;
			double a1 = (t->r01 * t->r22 - t->r02 * t->r12) / det, a2 = (t->r02 * t->r11 - t->r01 * t->r12) / det;
			c[k][0] = a1 > 15.9 ? 15.9 : a1 < -15.9 ? -15.9 : a1;
			c[k][1] = a2 > 15.9 ? 15.9 : a2 < -15.9 ? -15.9 : a2;
		}
	}
	for (int k = 0; k < 8; k++) {
		coefs[2 * k] = clamp16((int)lround(c[k][0] * 2048));
		coefs[2 * k + 1] = clamp16((int)lround(c[k][1] * 2048));
	}
}

// One frame with predictor pair p and scale sc from history (h1, h2): its squared error, nibbles and new history.
// It stops (the nibbles and history then unset) as soon as its error reaches `limit`: it can't be the frame's
// choice then. (Integer math: every value here is a whole number, as exact as the doubles it was once done in.)
static int64_t tryFrame(const int16_t* x, int len, const int16_t* coefs, int p, int sc, int h1, int h2, int64_t limit,
                        uint8_t nib[FRAME], int* outH1, int* outH2)
{
	int64_t err = 0;
	int c1 = coefs[2 * p], c2 = coefs[2 * p + 1];
	int k = 11 + sc;
	int64_t half = (int64_t)1 << (k - 1);
	for (int i = 0; i < FRAME; i++) {
		int target = i < len ? x[i] : 0;
		int pred = c1 * h1 + c2 * h2;
		// the nibble whose decode lands closest to the target: (target * 2048 - 1024 - pred) / 2^k rounded half
		// away from zero, then its neighbours
		int64_t num = (int64_t)target * 2048 - 1024 - pred;
		int64_t r = num >= 0 ? (num + half) >> k : -((-num + half) >> k);
		int q = r < -8 ? -8 : r > 7 ? 7 : (int)r;
		int best = q, bestDec = 0;
		int64_t bestErr = INT64_MAX;
		for (int d = -1; d <= 1; d++) {
			int qq = q + d;
			if (qq < -8 || qq > 7)
				continue;
			int dec = clamp16((((qq << sc) << 11) + 1024 + pred) >> 11);
			int64_t e = (int64_t)(dec - target) * (dec - target);
			if (e < bestErr) {
				bestErr = e;
				best = qq;
				bestDec = dec;
			}
		}
		if (i < len) {
			err += bestErr;
			if (err >= limit)
				return err;
		}
		nib[i] = (uint8_t)(best & 0xF);
		h2 = h1;
		h1 = bestDec;
	}
	*outH1 = h1;
	*outH2 = h2;
	return err;
}

int main(int argc, char** argv)
{
	bool analyzeOnly = false;
	const char* coefsPath = NULL;
	int h1 = 0, h2 = 0;
	int a = 1;
	for (; a < argc && argv[a][0] == '-'; a++) {
		if (!strcmp(argv[a], "-a"))
			analyzeOnly = true;
		else if (!strcmp(argv[a], "-c") && a + 1 < argc)
			coefsPath = argv[++a];
		else if (!strcmp(argv[a], "-h") && a + 2 < argc) {
			h1 = atoi(argv[++a]);
			h2 = atoi(argv[++a]);
		}
	}
	if (argc - a != 2) {
		fprintf(stderr, "usage: dspadpcm [-a] [-c coefs.bin] [-h hist1 hist2] <in.raw> <out.bin>\n");
		return 1;
	}
	const char* inPath = argv[a], *outPath = argv[a + 1];
	FILE* f = fopen(inPath, "rb");
	if (!f)
		return 2;
	fseek(f, 0, SEEK_END);
	long bytes = ftell(f);
	fseek(f, 0, SEEK_SET);
	int n = (int)(bytes / 2);
	int16_t* s = malloc((size_t)(n > 0 ? n : 1) * 2);
	if (fread(s, 2, (size_t)n, f) != (size_t)n)
		return 3;
	fclose(f);
	int frames = (n + FRAME - 1) / FRAME;
	int16_t coefs[16];
	if (coefsPath) {
		FILE* c = fopen(coefsPath, "rb");
		if (!c || fread(coefs, 2, 16, c) != 16)
			return 5;
		fclose(c);
	} else {
		FrameStats* st = malloc((size_t)(frames + 1) * sizeof(FrameStats));
		clusterCoefs(st, frameStats(s, n, st), coefs);
	}
	if (analyzeOnly) {
		FILE* g = fopen(outPath, "wb");
		if (!g)
			return 4;
		fwrite(coefs, 2, 16, g);
		fclose(g);
		return 0;
	}
	uint8_t* out = calloc((size_t)frames + 1, 8);
	int guessP = 0, guessS = 0;
	for (int fr = 0; fr < frames; fr++) {
		const int16_t* x = s + fr * FRAME;
		int len = n - fr * FRAME < FRAME ? n - fr * FRAME : FRAME;
		// Each frame takes the first pair and scale (in their order) that decode it with the least error. The last
		// frame's choice first, whole: no choice has more error than it, so the others stop once they reach it (one
		// with as little still counts: it may come first)
		uint8_t nib[FRAME];
		int nh1, nh2;
		int64_t bestErr = tryFrame(x, len, coefs, guessP, guessS, h1, h2, INT64_MAX, nib, &nh1, &nh2) + 1;
		uint8_t bestNib[FRAME];
		int bestP = 0, bestS = 0, bh1 = 0, bh2 = 0;
		for (int p = 0; p < 8; p++)
			for (int sc = 0; sc <= 11; sc++) {
				int64_t e = tryFrame(x, len, coefs, p, sc, h1, h2, bestErr, nib, &nh1, &nh2);
				if (e < bestErr) {
					bestErr = e;
					memcpy(bestNib, nib, FRAME);
					bestP = p;
					bestS = sc;
					bh1 = nh1;
					bh2 = nh2;
				}
				if (e == 0)
					break;
			}
		uint8_t* o = out + fr * 8;
		o[0] = (uint8_t)(bestP << 4 | bestS);
		for (int i = 0; i < 7; i++)
			o[1 + i] = (uint8_t)(bestNib[2 * i] << 4 | bestNib[2 * i + 1]);
		h1 = bh1;
		h2 = bh2;
		guessP = bestP;
		guessS = bestS;
	}
	FILE* g = fopen(outPath, "wb");
	if (!g)
		return 4;
	fwrite(coefs, 2, 16, g);
	fwrite(out, 8, (size_t)frames, g);
	fclose(g);
	return 0;
}
