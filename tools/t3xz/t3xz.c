// t3xz: compresses an uncompressed .t3x (tex3ds -z none) exactly as tex3ds -z auto would have, much faster.
//
//   t3xz <in.t3x> <out.t3x>
//
// tex3ds's -z auto (devkitPro tex3ds, source/tex3ds.cpp compressAuto) compresses the texture data every way it knows,
// in the order none, LZ10, LZ11, Huffman, RLE, and keeps the first of the smallest. Its LZ10 and LZ11 (source/lzss.cpp)
// look for each match by scanning the whole 4 KB window byte by byte, three times for most positions (a lazy match
// check looks one byte ahead and one match ahead): about 3 s for a 1024x1024 sheet. This makes the same choices (each
// position's match: the longest in the window, the farthest of those, but the nearest once one reaches the length
// cap; the same lazy check, the same tokens), finding them through chains of the positions with the same next 3 bytes,
// each position's result kept for the checks that ask again.
//
// Huffman: its output is at least the data's entropy; when that alone could beat the others, t3xz doesn't decide and
// exits with 3 (the caller then runs tex3ds -z auto itself). Exit 0: written; 1: usage; 2: can't read or write;
// 3: run tex3ds -z auto instead; 4: not an uncompressed .t3x.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WINDOW 4096
#define LZ10_MAX 18
#define LZ11_MAX 65808

typedef struct {
	uint8_t* p;
	size_t n, cap;
} Buf;

static void put(Buf* b, uint8_t v)
{
	if (b->n == b->cap) {
		b->cap = b->cap ? b->cap * 2 : 1 << 16;
		b->p = realloc(b->p, b->cap);
	}
	b->p[b->n++] = v;
}

static void putn(Buf* b, const uint8_t* s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		put(b, s[i]);
}

static void pad4(Buf* b)
{
	while (b->n & 3)
		put(b, 0);
}

// (tex3ds's compressionHeader)
static void header(Buf* b, uint8_t type, size_t size)
{
	put(b, size >= 0x1000000 ? type | 0x80 : type);
	put(b, (uint8_t)size);
	put(b, (uint8_t)(size >> 8));
	put(b, (uint8_t)(size >> 16));
	if (size >= 0x1000000) {
		put(b, (uint8_t)(size >> 24));
		put(b, 0);
		put(b, 0);
		put(b, 0);
	}
}

static const uint8_t* D;  // the data
static size_t N;
static int32_t* chain;    // each position's previous one with the same next 3 bytes (-1 none)
static uint32_t* run;     // how many bytes from each position are the same as it

// How many bytes at p and q (p < q) are the same, up to cap
static size_t lcp(size_t p, size_t q, size_t cap)
{
	size_t k = 0;
	while (k < cap) {
		// (runs of one byte: compared whole)
		size_t rp = run[p + k], rq = run[q + k];
		if (D[p + k] != D[q + k])
			return k;
		if (rp != rq)
			return k + (rp < rq ? rp : rq) < cap ? k + (rp < rq ? rp : rq) : cap;
		k += rp;
		// (then a word at a time while they're the same)
		while (k + 8 <= cap && q + k + 8 <= N) {
			uint64_t a, c;
			memcpy(&a, D + p + k, 8);
			memcpy(&c, D + q + k, 8);
			if (a != c) {
				k += __builtin_ctzll(a ^ c) >> 3;
				return k < cap ? k : cap;
			}
			k += 8;
		}
		if (k >= cap)
			return cap;
	}
	return cap;
}

// tex3ds's find_best_match(start, buffer + q, min(remaining, maxLen), WINDOW): the match length (0 when under 3: then
// it's never used) and where; memo: each position's answer, kept (len -1: not yet)
typedef struct {
	int32_t len, pos;
} Match;

static Match best(size_t q, size_t maxLen, Match* memo)
{
	if (memo[q].len >= 0)
		return memo[q];
	size_t cap = N - q < maxLen ? N - q : maxLen;
	Match m = { 0, -1 };
	if (cap >= 3) {
		size_t lo = q > WINDOW ? q - WINDOW : 0, bestLen = 0;
		for (int32_t p = chain[q]; p >= 0 && (size_t)p >= lo; p = chain[p]) {
			// (nearest first: one as long as the best so far takes over, so the farthest of the longest wins,
			// unless one reaches the cap: the scan stops there)
			if (bestLen > 3 && D[p + bestLen - 1] != D[q + bestLen - 1])
				continue;
			size_t l = lcp(p, q, cap);
			if (l >= bestLen) {
				bestLen = l;
				m.pos = p;
			}
			if (bestLen == cap)
				break;
		}
		m.len = (int32_t)bestLen;
		if (bestLen < 3)
			m.len = 0;
	}
	memo[q] = m;
	return m;
}

// tex3ds's lzssCommonEncode
static void lz(Buf* out, int lz11)
{
	size_t maxLen = lz11 ? LZ11_MAX : LZ10_MAX;
	Match* memo = malloc(N * sizeof(Match));
	for (size_t i = 0; i < N; i++)
		memo[i].len = -1;
	header(out, lz11 ? 0x11 : 0x10, N);
	size_t code = out->n;
	put(out, 0);
	int shift = 7;
	size_t q = 0, len = N;
	while (len > 0) {
		size_t tmplen;
		int32_t pos = -1;
		if (q != 0) {
			Match m = best(q, maxLen, memo);
			tmplen = (size_t)m.len;
			pos = m.pos;
		} else
			tmplen = 1;
		if (tmplen > 2 && tmplen < len) {
			size_t skip = (size_t)best(q + 1, maxLen, memo).len, next = (size_t)best(q + tmplen, maxLen, memo).len;
			if (skip < 3)
				skip = 1;
			if (next < 3)
				next = 1;
			if (tmplen + next <= skip + 1)
				tmplen = 1;
		}
		if (tmplen < 3) {
			put(out, D[q]);
			tmplen = 1;
		} else {
			out->p[code] |= (uint8_t)(1 << shift);
			size_t disp = q - (size_t)pos - 1;
			if (!lz11) {
				put(out, (uint8_t)(((tmplen - 3) << 4) | (disp >> 8)));
				put(out, (uint8_t)disp);
			} else if (tmplen <= 0x10) {
				put(out, (uint8_t)(((tmplen - 1) << 4) | (disp >> 8)));
				put(out, (uint8_t)disp);
			} else if (tmplen <= 0x110) {
				put(out, (uint8_t)((tmplen - 0x11) >> 4));
				put(out, (uint8_t)(((tmplen - 0x11) << 4) | (disp >> 8)));
				put(out, (uint8_t)disp);
			} else {
				put(out, (uint8_t)((1 << 4) | (tmplen - 0x111) >> 12));
				put(out, (uint8_t)((tmplen - 0x111) >> 4));
				put(out, (uint8_t)(((tmplen - 0x111) << 4) | (disp >> 8)));
				put(out, (uint8_t)disp);
			}
		}
		q += tmplen;
		len -= tmplen;
		if (shift == 0 && len != 0) {
			shift = 8;
			code = out->n;
			put(out, 0);
		}
		if (shift != 0)
			--shift;
	}
	pad4(out);
	free(memo);
}

// tex3ds's rleEncode
static void rle(Buf* out)
{
	header(out, 0x30, N);
	const uint8_t *src = D, *save = D, *end = D + N;
	size_t saveLen = 0, r;
	while (src < end) {
		for (r = 1; src + r < end && r < 130; ++r)
			if (src[r] != *src)
				break;
		if (r < 3) {
			++src;
			++saveLen;
		}
		if (saveLen == 128 || (saveLen > 0 && r > 2)) {
			put(out, (uint8_t)(saveLen - 1));
			putn(out, save, saveLen);
			save += saveLen;
			saveLen = 0;
		}
		if (r > 2) {
			put(out, (uint8_t)(0x80 | (r - 3)));
			put(out, *src);
			src += r;
			save = src;
		}
	}
	if (saveLen) {
		put(out, (uint8_t)(saveLen - 1));
		putn(out, save, saveLen);
	}
	pad4(out);
}

int main(int argc, char** argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: t3xz <in.t3x (tex3ds -z none)> <out.t3x>\n");
		return 1;
	}
	FILE* f = fopen(argv[1], "rb");
	if (!f)
		return 2;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* file = malloc((size_t)size + 8);
	if (size < 5 || fread(file, 1, (size_t)size, f) != (size_t)size)
		return 2;
	fclose(f);
	// (the header: u16 subimage count, u8 params, u8 format, u8 mipmaps, 12 bytes a subimage; then the data, behind its
	// compression header: type 0 and its size)
	size_t prefix = 5 + 12 * (size_t)(file[0] | file[1] << 8);
	if ((size_t)size < prefix + 4 || (file[prefix] & 0x7F) != 0)
		return 4;
	size_t n = file[prefix + 1] | file[prefix + 2] << 8 | (size_t)file[prefix + 3] << 16, hdr = 4;
	if (file[prefix] & 0x80) {
		n |= (size_t)file[prefix + 4] << 24;
		hdr = 8;
	}
	if (prefix + ((hdr + n + 3) & ~(size_t)3) != (size_t)size)
		return 4;
	D = file + prefix + hdr;
	N = n;

	// The chains (exact 3-byte keys) and the runs
	chain = malloc((N + 1) * sizeof(int32_t));
	run = malloc((N + 1) * sizeof(uint32_t));
	int32_t* head = malloc(sizeof(int32_t) << 24);
	memset(head, 0xFF, sizeof(int32_t) << 24);
	for (size_t i = 0; i < N; i++) {
		if (i + 2 < N) {
			uint32_t key = D[i] | D[i + 1] << 8 | (uint32_t)D[i + 2] << 16;
			chain[i] = head[key];
			head[key] = (int32_t)i;
		} else
			chain[i] = -1;
	}
	free(head);
	run[N] = 0;
	for (size_t i = N; i-- > 0;)
		run[i] = i + 1 < N && D[i + 1] == D[i] ? run[i + 1] + 1 : 1;

	// none, LZ10, LZ11, (Huffman), RLE: the first of the smallest
	Buf bestOut = { 0 }, out = { 0 };
	header(&bestOut, 0x00, N);
	putn(&bestOut, D, N);
	pad4(&bestOut);
	for (int mode = 0; mode < 2; mode++) {
		out.n = 0;
		lz(&out, mode);
		if (out.n < bestOut.n) {
			Buf t = bestOut;
			bestOut = out;
			out = t;
		}
	}
	// Huffman: at least its 4-byte header and the data's entropy (any prefix code); when that's not under the best,
	// it can't be chosen (it has to be smaller)
	size_t counts[256] = { 0 };
	for (size_t i = 0; i < N; i++)
		counts[D[i]]++;
	double bits = 0;
	for (int s = 0; s < 256; s++)
		if (counts[s])
			bits += (double)counts[s] * log2((double)N / (double)counts[s]);
	if (4 + floor(bits / 8) - 1 < (double)bestOut.n)
		return 3;
	out.n = 0;
	rle(&out);
	if (out.n < bestOut.n) {
		Buf t = bestOut;
		bestOut = out;
		out = t;
	}

	FILE* g = fopen(argv[2], "wb");
	if (!g)
		return 2;
	fwrite(file, 1, prefix, g);
	fwrite(bestOut.p, 1, bestOut.n, g);
	if (fclose(g) != 0)
		return 2;
	return 0;
}
