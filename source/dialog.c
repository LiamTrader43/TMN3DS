#include "dialog.h"

#include <string.h>

int dialogUtf8Decode(const char* s, uint32_t* out, int max)
{
	int n = 0;
	const unsigned char* p = (const unsigned char*)s;
	while (*p && n < max) {
		uint32_t c = *p++;
		if (c >= 0xF0 && p[0] && p[1] && p[2]) {
			c = ((c & 7) << 18) | ((p[0] & 63u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u);
			p += 3;
		} else if (c >= 0xE0 && p[0] && p[1]) {
			c = ((c & 15) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u);
			p += 2;
		} else if (c >= 0xC0 && p[0]) {
			c = ((c & 31) << 6) | (p[0] & 63u);
			p += 1;
		}
		out[n++] = c;
	}
	return n;
}

void dialogUtf8Encode(const uint32_t* s, int n, char* out, int max)
{
	int k = 0;
	for (int i = 0; i < n; i++) {
		uint32_t c = s[i];
		if (c < 0x80 && k + 1 < max) {
			out[k++] = (char)c;
		} else if (c < 0x800 && k + 2 < max) {
			out[k++] = (char)(0xC0 | (c >> 6));
			out[k++] = (char)(0x80 | (c & 63));
		} else if (c < 0x10000 && k + 3 < max) {
			out[k++] = (char)(0xE0 | (c >> 12));
			out[k++] = (char)(0x80 | ((c >> 6) & 63));
			out[k++] = (char)(0x80 | (c & 63));
		} else if (c >= 0x10000 && k + 4 < max) {
			out[k++] = (char)(0xF0 | (c >> 18));
			out[k++] = (char)(0x80 | ((c >> 12) & 63));
			out[k++] = (char)(0x80 | ((c >> 6) & 63));
			out[k++] = (char)(0x80 | (c & 63));
		}
	}
	out[k] = 0;
}

void dialogUpdateTextWidth(Dialog* d)
{
	d->textWidth = d->boxW - d->textOffsetX * 2.0f;
	d->linesPerBox = 1;
	if (d->lineOffsetY > 0)
		d->linesPerBox = (int)((d->boxH - d->textOffsetY * 2.0f) / d->lineOffsetY);
}

static void addLine(Dialog* d, const uint32_t* s, int n, int* used)
{
	if (d->lineCount >= DIALOG_MAX_LINES || *used + n > DIALOG_MAX_TEXT)
		return;
	memcpy(&d->lines[*used], s, (size_t)n * sizeof(uint32_t));
	d->lineStart[d->lineCount] = *used;
	d->lineLength[d->lineCount] = n;
	d->lineCount++;
	*used += n;
}

// Dialog.ParseText: the text broken into lines no wider than the text width at its spaces (and at its line
// breaks); the action and color codes aren't in the cutscenes' text
static void parseText(Dialog* d, const uint32_t* text, int len, DialogMeasure measure, void* ctx)
{
	d->lineCount = 0;
	int used = 0;
	uint32_t sb[DIALOG_MAX_TEXT];
	int sbLen = 0;
	int num = 0, num2 = 0;
	bool flag = false;
	for (int i = 0; i < len; i++) {
		uint32_t c = text[i];
		int num3 = measure(ctx, sb, sbLen);
		if (c == ' ' || flag) {
			if ((float)num3 > d->textWidth || flag) {
				flag = false;
				if (num2 > 0) {
					int count = i - num; // (StringBuilder.Remove(num2, i - num))
					if (num2 + count > sbLen)
						count = sbLen - num2;
					memmove(&sb[num2], &sb[num2 + count], (size_t)(sbLen - num2 - count) * sizeof(uint32_t));
					sbLen -= count;
				} else {
					if (sbLen > 0)
						sbLen--;
					num = i - 2;
				}
				addLine(d, sb, sbLen, &used);
				sbLen = 0;
				i = num;
				num2 = 0;
			} else {
				num = i;
				num2 = sbLen;
				if (sbLen > 0 && sbLen < DIALOG_MAX_TEXT)
					sb[sbLen++] = ' ';
			}
			continue;
		}
		if (c == '\n') {
			addLine(d, sb, sbLen, &used);
			sbLen = 0;
			num = i;
			num2 = 0;
		} else if (sbLen < DIALOG_MAX_TEXT) {
			sb[sbLen++] = c;
		}
	}
	if ((float)measure(ctx, sb, sbLen) > d->textWidth && num2 != 0) {
		addLine(d, sb, num2, &used);
		int cut = num2 + 1 < sbLen ? num2 + 1 : sbLen; // (StringBuilder.Remove(0, num2 + 1))
		memmove(sb, &sb[cut], (size_t)(sbLen - cut) * sizeof(uint32_t));
		sbLen -= cut;
	}
	if (sbLen > 0)
		addLine(d, sb, sbLen, &used);
}

static int lineIndex(const Dialog* d) { return d->currentBlock * d->linesPerBox + d->currentLine; }
static bool onLastLine(const Dialog* d) { return lineIndex(d) + 1 >= d->lineCount; }
static bool onLastBlockLine(const Dialog* d) { return d->currentLine + 1 >= d->linesPerBox; }
static int lineLength(const Dialog* d, int i) { return i >= 0 && i < d->lineCount ? d->lineLength[i] : 0; }

void dialogPlay(Dialog* d, const char* utf8, float duration, DialogMeasure measure, void* ctx)
{
	dialogUpdateTextWidth(d);
	uint32_t text[DIALOG_MAX_TEXT];
	int len = dialogUtf8Decode(utf8, text, DIALOG_MAX_TEXT);
	d->waitForNextDuration = 0;
	if (len > 0) {
		d->done = false;
		d->delayLetter = d->textSpeed;
		d->currentLetter = d->currentLine = d->currentBlock = 0;
		d->initialized = true;
		d->waitForNext = false;
		parseText(d, text, len, measure, ctx);
	}
	if (d->lineCount > 0 && d->linesPerBox > 0)
		d->waitForNextTimer = d->waitForNextDuration = duration / ((float)d->lineCount / (float)d->linesPerBox);
}

// Dialog.Stop (ClearOnDone)
static void stop(Dialog* d)
{
	d->lineCount = 0;
	d->done = true;
}

// Dialog.Advance
static void advance(Dialog* d)
{
	if (onLastLine(d)) {
		stop(d);
	} else {
		d->currentBlock++;
		d->currentLine = 0;
		d->currentLetter = d->textSpeed <= 0 ? lineLength(d, lineIndex(d)) : 0;
	}
	d->waitForNext = false;
}

void dialogTick(Dialog* d, float dt)
{
	if (!d->done && !d->initialized) {
		if (d->waitForNext && d->waitForNextDuration > 0) {
			d->waitForNextTimer -= dt;
			if (d->waitForNextTimer <= 0) {
				d->waitForNextTimer = d->waitForNextDuration;
				advance(d);
			}
		}
		if (d->done)
			return; // (not playing any more: no letters, and _initialized stays)
		if (!d->waitForNext) {
			int num = 1;
			if (d->textSpeed > 0) {
				num = (int)(dt / d->textSpeed);
				num = num > 1 ? num : 1;
			}
			while (num > 0) {
				if (d->delayLetter > 0)
					d->delayLetter -= dt;
				if (d->delayLetter <= 0) {
					if (d->currentLetter >= lineLength(d, lineIndex(d)) - 1) {
						if (onLastLine(d) || onLastBlockLine(d)) {
							d->waitForNext = true;
						} else {
							d->currentLine++;
							d->currentLetter = 0;
						}
					} else {
						d->currentLetter++;
					}
					int li = lineIndex(d);
					if (!d->done && d->currentLetter < lineLength(d, li) && d->lines[d->lineStart[li] + d->currentLetter] != ' ')
						d->delayLetter = d->textSpeed;
				}
				num--;
			}
		}
	}
	d->initialized = false;
}

void dialogGoToEndOfBlock(Dialog* d)
{
	int n = d->linesPerBox < d->lineCount - d->currentBlock * d->linesPerBox ? d->linesPerBox
	                                                                        : d->lineCount - d->currentBlock * d->linesPerBox;
	d->currentLine = n - 1;
	d->waitForNext = true; // (ClearOnDone: never done here)
}
