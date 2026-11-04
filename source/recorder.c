#include "recorder.h"
#include <stdlib.h>
#include <string.h>

// An array with room for one more (doubling): the array, maybe moved; NULL if there's no memory (the log then full,
// the array as it was)
static void* grow(RecLog* l, void* items, int* cap, int count, size_t size)
{
	if (l->full)
		return NULL;
	if (count < *cap)
		return items;
	int want = *cap ? *cap * 2 : 256;
	void* p = realloc(items, (size_t)want * size);
	if (!p) {
		l->full = true;
		return NULL;
	}
	*cap = want;
	return p;
}

void* recLogReset(RecLog* l, size_t startSize)
{
	recLogFree(l);
	l->start = calloc(1, startSize);
	if (!l->start) {
		l->full = true;
		return NULL;
	}
	l->startSize = startSize;
	return l->start;
}

void recLogFree(RecLog* l)
{
	free(l->start);
	free(l->runs);
	free(l->runFrames);
	free(l->events);
	free(l->rngs);
	free(l->prints);
	memset(l, 0, sizeof(*l));
}

// A copy of count items (NULL for none, or once *ok is false; *ok false if there's no memory)
static void* copyItems(const void* src, int count, size_t size, bool* ok)
{
	if (count <= 0 || !*ok)
		return NULL;
	void* p = malloc((size_t)count * size);
	if (!p) {
		*ok = false;
		return NULL;
	}
	memcpy(p, src, (size_t)count * size);
	return p;
}

bool recLogCopy(RecLog* dst, const RecLog* src)
{
	recLogFree(dst);
	bool ok = true;
	*dst = *src;
	dst->start = copyItems(src->start, 1, src->startSize, &ok);
	dst->runs = copyItems(src->runs, src->runCount, sizeof(RecInput), &ok);
	dst->runFrames = copyItems(src->runFrames, src->runCount, sizeof(uint32_t), &ok);
	dst->events = copyItems(src->events, src->eventCount, sizeof(RecEvent), &ok);
	dst->rngs = copyItems(src->rngs, src->rngCount, sizeof(Random), &ok);
	dst->prints = copyItems(src->prints, src->printCount, sizeof(uint32_t), &ok);
	// (the copy holds just what it needs)
	dst->runCap = dst->runCount;
	dst->eventCap = dst->eventCount;
	dst->rngCap = dst->rngCount;
	dst->printCap = dst->printCount;
	if (!ok)
		recLogFree(dst);
	return ok;
}

void recLogAddEvent(RecLog* l, int idleTicks, int shake, const Random* rng)
{
	RecEvent* events = grow(l, l->events, &l->eventCap, l->eventCount, sizeof(RecEvent));
	if (!events)
		return;
	l->events = events;
	int index = -1;
	if (rng) {
		Random* rngs = grow(l, l->rngs, &l->rngCap, l->rngCount, sizeof(Random));
		if (!rngs)
			return;
		l->rngs = rngs;
		index = l->rngCount;
		rngs[l->rngCount++] = *rng;
	}
	events[l->eventCount++] = (RecEvent){ l->frames, (uint16_t)(idleTicks > 0xFFFF ? 0xFFFF : idleTicks), (int8_t)shake,
	                                      index };
}

void recLogAddFrame(RecLog* l, const RecInput* in)
{
	if (l->full)
		return;
	// (the same input as the last frame's: its run one longer)
	if (l->runCount && !memcmp(&l->runs[l->runCount - 1], in, sizeof(*in))) {
		l->runFrames[l->runCount - 1]++;
		l->frames++;
		return;
	}
	if (l->runCount == l->runCap) {
		int cap = l->runCap;
		RecInput* runs = grow(l, l->runs, &cap, l->runCount, sizeof(RecInput));
		if (!runs)
			return;
		l->runs = runs;
		uint32_t* runFrames = realloc(l->runFrames, (size_t)cap * sizeof(uint32_t));
		if (!runFrames) {
			l->full = true;
			return;
		}
		l->runFrames = runFrames;
		l->runCap = cap;
	}
	l->runs[l->runCount] = *in;
	l->runFrames[l->runCount++] = 1;
	l->frames++;
}

void recLogAddPrint(RecLog* l, uint32_t print)
{
	uint32_t* prints = grow(l, l->prints, &l->printCap, l->printCount, sizeof(uint32_t));
	if (!prints)
		return;
	l->prints = prints;
	prints[l->printCount++] = print;
}

size_t recLogBytes(const RecLog* l)
{
	return l->startSize + (size_t)l->runCap * (sizeof(RecInput) + sizeof(uint32_t)) +
	       (size_t)l->eventCap * sizeof(RecEvent) + (size_t)l->rngCap * sizeof(Random) +
	       (size_t)l->printCap * sizeof(uint32_t);
}

void recCursorStart(RecCursor* c, const RecLog* l)
{
	*c = (RecCursor){ l, 0, 0, 0, 0 };
}

bool recCursorNext(RecCursor* c, const RecEvent** ev, RecInput* in)
{
	const RecLog* l = c->l;
	*ev = NULL;
	if (c->frame >= l->frames || c->run >= l->runCount)
		return false;
	if (c->event < l->eventCount && l->events[c->event].frame == c->frame)
		*ev = &l->events[c->event++];
	*in = l->runs[c->run];
	if ((uint32_t)++c->inRun >= l->runFrames[c->run]) {
		c->run++;
		c->inRun = 0;
	}
	c->frame++;
	return true;
}
