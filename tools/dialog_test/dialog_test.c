// Lays out the packed cutscenes' dialog text with the port's Dialog (source/dialog.c) and the packed fonts' metrics,
// printing each dialog's lines ("  |line|"), to compare with the game's (TMNTExtract dialoglines).
//
//   dialog_test <romfsDir> Cutscene...
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dialog.h"

typedef struct {
	uint32_t code;
	uint16_t x, y, w, h, ox, oy, ow, oh;
	int16_t  offsetY, kerning;
} Glyph;

typedef struct {
	Glyph* glyphs;
	int    count, spacing, spaceSize;
} Font;

static char* readAll(const char* path, size_t* size)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char* b = malloc((size_t)n + 1);
	if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
		free(b);
		b = NULL;
	}
	fclose(f);
	if (b)
		b[n] = 0;
	*size = (size_t)n;
	return b;
}

static int loadFont(Font* f, const char* romfs, const char* name)
{
	char path[512];
	snprintf(path, sizeof(path), "%s/font/%s.fnt", romfs, name);
	size_t size;
	char* b = readAll(path, &size);
	if (!b || memcmp(b, "TFNT", 4) != 0)
		return 0;
	uint16_t count;
	int16_t hdr[3];
	memcpy(&count, b + 4, 2);
	memcpy(hdr, b + 6, 6);
	f->glyphs = (Glyph*)(b + 12);
	f->count = count;
	f->spacing = hdr[0];
	f->spaceSize = hdr[1];
	return 1;
}

static const Glyph* glyphFor(const Font* f, uint32_t code)
{
	for (int i = 0; i < f->count; i++)
		if (f->glyphs[i].code == code)
			return &f->glyphs[i];
	if (code == 8211 || code == 12540)
		return glyphFor(f, '-');
	return NULL;
}

// (font.c's fontMeasureWidth)
static int measure(void* ctx, const uint32_t* s, int n)
{
	const Font* f = ctx;
	float w = 0;
	for (int i = 0; i < n; i++) {
		if (s[i] == ' ' || s[i] == 160) {
			w += (float)f->spaceSize;
			continue;
		}
		const Glyph* g = glyphFor(f, s[i]);
		if (!g)
			continue;
		w += (float)g->w;
		if (i < n - 1)
			w += (float)(f->spacing + g->kerning);
	}
	return (int)w;
}

static void unescape(char* s)
{
	char* o = s;
	for (; *s; s++) {
		if (s[0] == '\\' && s[1] == 'n') {
			*o++ = '\n';
			s++;
		} else {
			*o++ = *s;
		}
	}
	*o = 0;
}

int main(int argc, char** argv)
{
	if (argc < 3) {
		fprintf(stderr, "dialog_test <romfsDir> Cutscene...\n");
		return 1;
	}
	for (int a = 2; a < argc; a++) {
		char path[512];
		snprintf(path, sizeof(path), "%s/cutscene/%s.txt", argv[1], argv[a]);
		size_t size;
		char* t = readAll(path, &size);
		if (!t) {
			fprintf(stderr, "%s: missing\n", path);
			continue;
		}
		Dialog casts[32];
		Font fonts[32];
		int isDialog[32] = { 0 }, castCount = 0;
		for (char* line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
			char* f[20];
			int n = 0;
			f[n++] = line;
			for (char* p = line; *p && n < 20; p++)
				if (*p == '\t') {
					*p = 0;
					f[n++] = p + 1;
				}
			if (!strcmp(f[0], "cast") && castCount < 32) {
				castCount++;
			} else if (!strcmp(f[0], "dialogcast") && n >= 18 && castCount < 32) {
				Dialog* d = &casts[castCount];
				memset(d, 0, sizeof(*d));
				d->boxW = (float)atof(f[2]);
				d->boxH = (float)atof(f[3]);
				d->textOffsetX = (float)atof(f[4]);
				d->textOffsetY = (float)atof(f[5]);
				d->lineOffsetX = (float)atof(f[6]);
				d->lineOffsetY = (float)atof(f[7]);
				d->textSpeed = (float)atof(f[10]);
				if (!loadFont(&fonts[castCount], argv[1], f[9]))
					fprintf(stderr, "font %s missing\n", f[9]);
				isDialog[castCount++] = 1;
			} else if (!strcmp(f[0], "dialog") && n >= 5) {
				int c = atoi(f[1]);
				if (c < 0 || c >= castCount || !isDialog[c])
					continue;
				unescape(f[4]);
				dialogPlay(&casts[c], f[4], (float)atof(f[3]), measure, &fonts[c]);
				printf("%d per box\n", casts[c].linesPerBox);
				for (int i = 0; i < casts[c].lineCount; i++) {
					char buf[DIALOG_MAX_TEXT * 4 + 1];
					dialogUtf8Encode(&casts[c].lines[casts[c].lineStart[i]], casts[c].lineLength[i], buf, sizeof(buf));
					printf("  |%s|\n", buf);
				}
			}
		}
		free(t);
	}
	return 0;
}
