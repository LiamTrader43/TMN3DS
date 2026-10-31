#include "lz11.h"

#include <string.h>

// An LZ11 stream (tex3ds's compression) into `out`: a run of one byte set at once, a long copy at once, the others four
// bytes at a time (libctru's decoder copies every byte on its own: the sheets' empty space, most of what they hold, is
// copies; this decodes them about twice as fast). False if it's broken.
bool lz11Decode(const uint8_t* in, size_t inSize, uint8_t* out, size_t outSize)
{
	const uint8_t* end = in + inSize;
	uint8_t* o = out;
	uint8_t* oe = out + outSize;
	while (o < oe) {
		if (in >= end)
			return false;
		unsigned flags = *in++;
		for (int b = 0; b < 8 && o < oe; b++, flags <<= 1) {
			if (!(flags & 0x80)) {
				if (in >= end)
					return false;
				*o++ = *in++;
				continue;
			}
			if (end - in < 2)
				return false;
			unsigned b0 = in[0];
			size_t len, disp;
			if (b0 >> 4 == 0) {
				if (end - in < 3)
					return false;
				len = (((b0 & 0xF) << 4) | (in[1] >> 4)) + 0x11;
				disp = (((in[1] & 0xF) << 8) | in[2]) + 1;
				in += 3;
			} else if (b0 >> 4 == 1) {
				if (end - in < 4)
					return false;
				len = (((b0 & 0xF) << 12) | (in[1] << 4) | (in[2] >> 4)) + 0x111;
				disp = (((in[2] & 0xF) << 8) | in[3]) + 1;
				in += 4;
			} else {
				len = (b0 >> 4) + 1;
				disp = (((b0 & 0xF) << 8) | in[1]) + 1;
				in += 2;
			}
			if (disp > (size_t)(o - out))
				return false;
			if (len > (size_t)(oe - o))
				len = (size_t)(oe - o);
			const uint8_t* s = o - disp;
			if (disp == 1) {
				memset(o, *s, len);
				o += len;
			} else if (disp >= len && len > 16) {
				memcpy(o, s, len);
				o += len;
			} else if (disp >= 4) { // (short, or overlapping: four bytes at a time, each from at least four back)
				for (; len >= 4; len -= 4, o += 4, s += 4) {
					uint32_t w;
					memcpy(&w, s, 4);
					memcpy(o, &w, 4);
				}
				while (len--)
					*o++ = *s++;
			} else {
				while (len--)
					*o++ = *s++;
			}
		}
	}
	return true;
}

size_t lz11Size(const uint8_t* in, size_t inSize, size_t* head)
{
	if (inSize < 4 || in[0] != 0x11)
		return 0;
	size_t size = in[1] | in[2] << 8 | (size_t)in[3] << 16;
	*head = 4;
	if (!size && inSize >= 8) { // (16 MB or more: 32 bits after)
		size = in[4] | in[5] << 8 | (size_t)in[6] << 16 | (size_t)in[7] << 24;
		*head = 8;
	}
	return size;
}
