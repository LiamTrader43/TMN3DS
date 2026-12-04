#include "animdata.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define DELAY_EPSILON 1e-05f
#define NAME_INDEX_EMPTY 0xFFFF

// (FNV-1a of the name in lower case: names equal ignoring case hash the same)
static uint32_t nameHash(const char* s)
{
	uint32_t h = 2166136261u;
	for (; *s; s++)
		h = (h ^ (uint32_t)tolower((unsigned char)*s)) * 16777619u;
	return h;
}

// animFind's table. The animations go in in order, so of the names equal ignoring case (one probe sequence) the first
// is met first: the one the search in order finds. (Speed only: a set without one is searched in order.)
static void buildNameIndex(AnimSet* set)
{
	int n = set->hdr->animCount;
	if (n < 8 || n >= NAME_INDEX_EMPTY)
		return;
	uint32_t size = 16;
	while (size < (uint32_t)n * 2)
		size <<= 1;
	uint16_t* t = malloc(size * sizeof(uint16_t));
	if (!t)
		return;
	memset(t, 0xFF, size * sizeof(uint16_t));
	for (int i = 0; i < n; i++) {
		uint32_t k = nameHash(set->strings + set->anims[i].name) & (size - 1);
		while (t[k] != NAME_INDEX_EMPTY)
			k = (k + 1) & (size - 1);
		t[k] = (uint16_t)i;
	}
	set->nameIndex = t;
	set->nameIndexMask = size - 1;
}

// Each animation's attack reach (AnimatedObject2d.GetAttackBoxReach: the union of its frames' attack boxes named "", in
// order; empty if none), as character.c's animAttackReach works it out, once. (Speed only: an enemy's Reset asks for its
// attacks' reach; a stampede spawns rats by the dozen.)
static void buildAttackReach(AnimSet* set)
{
	const TanmHeader* h = set->hdr;
	if (!h->boxCount || !h->animCount)
		return;
	int32_t* out = malloc((size_t)h->animCount * 4 * sizeof(int32_t));
	if (!out)
		return;
	for (int a = 0; a < h->animCount; a++) {
		const TanmAnim* an = &set->anims[a];
		int x = 0, y = 0, w = 0, ht = 0;
		for (int f = 0; f < an->frameCount; f++) {
			const TanmFrame* fr = &set->frames[an->firstFrame + f];
			for (int i = 0; i < fr->attackCount; i++) {
				const TanmBox* b = &set->boxes[fr->boxFirst + i];
				if (set->strings[b->name] != 0)
					continue;
				int bx = b->x, by = b->y, bw = b->w, bh = b->h;
				if (w == 0 && ht == 0 && x == 0 && y == 0) { // (rectIsEmpty: the box itself; else rectUnion)
					x = bx, y = by, w = bw, ht = bh;
				} else {
					int ux = x < bx ? x : bx, uy = y < by ? y : by;
					int r = x + w > bx + bw ? x + w : bx + bw, bt = y + ht > by + bh ? y + ht : by + bh;
					x = ux, y = uy, w = r - ux, ht = bt - uy;
				}
			}
		}
		out[a * 4] = x, out[a * 4 + 1] = y, out[a * 4 + 2] = w, out[a * 4 + 3] = ht;
	}
	set->attackReach = out;
}

bool animDataParse(AnimSet* set, void* blob, size_t size)
{
	memset(set, 0, sizeof(*set));
	uint8_t* p = blob;
	set->blob = blob;
	const TanmHeader* h = set->hdr = (const TanmHeader*)p;
	if (size < sizeof(*h) || h->magic != TANM_MAGIC || h->version != TANM_VERSION) {
		animDataFree(set);
		return false;
	}
	p += sizeof(*h);
	set->sheetNames = (const uint32_t*)p;        p += h->sheetCount * sizeof(uint32_t);
	if (h->paletteGroups) {
		set->palettes = p;                       p += (size_t)(h->paletteRows ? h->paletteRows : 1) * h->paletteGroups * 1024;
		set->sheetGroups = p;                    p += (h->sheetCount + 3) & ~3;
	}
	set->frameImages = (const TanmFrameImage*)p; p += (size_t)h->variantCount * h->frameCount * sizeof(TanmFrameImage);
	set->anims = (const TanmAnim*)p;             p += h->animCount * sizeof(TanmAnim);
	set->frames = (const TanmFrame*)p;           p += h->frameCount * sizeof(TanmFrame);
	set->pieces = (const TanmPiece*)p;           p += h->pieceCount * sizeof(TanmPiece);
	set->boxes = (const TanmBox*)p;              p += h->boxCount * sizeof(TanmBox);
	set->anchors = (const TanmAnchor*)p;         p += h->anchorCount * sizeof(TanmAnchor);
	set->msgs = (const TanmMsg*)p;               p += h->msgCount * sizeof(TanmMsg);
	set->strings = (const char*)p;               p += h->stringBytes;
	if ((size_t)(p - (uint8_t*)blob) != size) {
		animDataFree(set);
		return false;
	}
	buildNameIndex(set);
	buildAttackReach(set);
	return true;
}

// An animator without animation data (AnimationData null: an object with no animation set): one animation of one
// frame that never ends, draws nothing and has no boxes; its frame rectangle is the 20 by 20 square at its position
const AnimSet* animEmptySet(void)
{
	static const TanmHeader hdr = { .magic = TANM_MAGIC, .version = TANM_VERSION, .variantCount = 1, .animCount = 1,
	                                .frameCount = 1, .stringBytes = 1 };
	static const TanmFrameImage image = { .pieceFirst = TANM_NONE };
	static const TanmAnim anim = { .name = 0, .firstFrame = 0, .frameCount = 1 };
	static const TanmFrame frame = { .duration = 3.4028235e38f, .rectW = 20, .rectH = 20 };
	static AnimSet set = { .hdr = &hdr, .frameImages = &image, .anims = &anim, .frames = &frame, .strings = "" };
	return &set;
}

void animDataFree(AnimSet* set)
{
	free(set->blob);
	free(set->nameIndex);
	free(set->attackReach);
	memset(set, 0, sizeof(*set));
}

const char* animString(const AnimSet* set, uint32_t offset)
{
	return set->strings + offset;
}

static bool equalsIgnoreCase(const char* a, const char* b)
{
	for (; *a && *b; a++, b++)
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
	return *a == *b;
}

int animFind(const AnimSet* set, const char* name)
{
	if (set->nameIndex) {
		uint32_t m = set->nameIndexMask;
		for (uint32_t k = nameHash(name) & m; set->nameIndex[k] != NAME_INDEX_EMPTY; k = (k + 1) & m)
			if (equalsIgnoreCase(animString(set, set->anims[set->nameIndex[k]].name), name))
				return set->nameIndex[k];
		return -1;
	}
	for (int i = 0; i < set->hdr->animCount; i++)
		if (equalsIgnoreCase(animString(set, set->anims[i].name), name))
			return i;
	return -1;
}

static const TanmFrame* currentFrame(const Animator* a)
{
	return &a->set->frames[animatorFrame(a)];
}

void (*gPlaySoundHook)(const char* name);
const AudioHooks* gAudioHooks;
bool gContextLoading;
static bool gNoMessages; // (an animator restarting without its messages)

// AnimatedObject2d.ProcessAnimationMessages for the current frame: its events, and its sounds (played while the
// animator is visible, its object audible on screen and the context not loading), in order.
static void fireEvents(Animator* a)
{
	if (gNoMessages)
		return;
	const TanmFrame* f = currentFrame(a);
	for (int i = 0; i < f->msgCount; i++) {
		const TanmMsg* m = &a->set->msgs[f->msgFirst + i];
		if (m->kind == TANM_MSG_EVENT) {
			if (a->onEvent)
				a->onEvent(a->eventCtx, a, animString(a->set, m->data));
		} else if (m->kind == TANM_MSG_SOUND && gPlaySoundHook && !a->audioOff && a->visible &&
		           (!a->audible || *a->audible) && !gContextLoading) {
			gPlaySoundHook(animString(a->set, m->data));
		}
	}
}

void animatorInit(Animator* a, const AnimSet* set)
{
	memset(a, 0, sizeof(*a));
	a->set = set;
	a->playSpeed = 1;
	a->visible = true;
	a->cycleOnLastFrame = set->anims[0].flags & TANM_ANIM_CYCLE_ON_LAST_FRAME;
	a->delay = currentFrame(a)->duration;
}

void animatorSetAnim(Animator* a, int anim)
{
	if (anim < 0) {
		a->anim = 0;
		return;
	}
	a->paused = false;
	a->visible = true;
	if (anim == a->anim)
		return;
	a->anim = anim < a->set->hdr->animCount ? anim : 0;
	a->reversed = false;
	a->frame = 0;
	a->finished = false;
	a->cycleOnLastFrame = a->set->anims[a->anim].flags & TANM_ANIM_CYCLE_ON_LAST_FRAME;
	a->delay = currentFrame(a)->duration;
	a->justChangedFrame = true;
	fireEvents(a);
}

void animatorSetData(Animator* a, const AnimSet* set)
{
	int anim = a->anim < 0 ? 0 : a->anim;
	if (anim > (int)set->hdr->animCount - 1)
		anim = (int)set->hdr->animCount - 1;
	a->set = set;
	a->frame = 0;
	a->anim = -1; // (_currentAnimationID = -1: the animation set again, its first frame's messages sent)
	animatorSetAnim(a, anim);
	a->delay = 0;
	a->finished = false;
}

void animatorReplay(Animator* a)
{
	a->frame = a->reversed ? a->set->anims[a->anim].frameCount - 1 : 0;
	a->justChangedFrame = true;
	fireEvents(a);
	a->paused = false;
	a->visible = true;
	a->finished = false;
	a->delay = currentFrame(a)->duration;
}

void animatorStop(Animator* a)
{
	a->visible = false;
	a->paused = true;
}

void animatorResume(Animator* a)
{
	a->visible = true;
	a->paused = false;
}

void animatorReset(Animator* a)
{
	// The current animation again from its start, without its messages.
	gNoMessages = true;
	int anim = a->anim < 0 ? 0 : a->anim;
	a->anim = -1;
	animatorSetAnim(a, anim);
	gNoMessages = false;
	a->playSpeed = 1;
}

void animatorSetFrame(Animator* a, int frame)
{
	int count = a->set->anims[a->anim].frameCount;
	a->frame = frame < 0 ? 0 : frame > count - 1 ? count - 1 : frame;
}

void animatorPlay(Animator* a, const char* name, bool keepFrame, float speed)
{
	int frame = a->frame;
	float delay = a->delay;
	// The game compares names exactly here, but looks animations up ignoring case.
	bool changed = strcmp(animatorName(a), name) != 0;
	animatorSetAnim(a, animFind(a->set, name));
	if (keepFrame) {
		animatorSetFrame(a, frame);
		a->delay = delay;
	} else if (!changed) {
		animatorReplay(a);
	}
	a->playSpeed = speed;
}

void animatorTick(Animator* a, float dt)
{
	a->justChangedFrame = false;
	if (a->paused)
		return;
	bool wasFinished = a->finished;
	a->finished = false;
	a->delay -= dt * a->playSpeed;
	if (!(a->delay < DELAY_EPSILON))
		return;
	a->delay = 0;
	int count = a->set->anims[a->anim].frameCount;
	if ((!a->reversed && a->frame + 1 >= count) || (a->reversed && a->frame == 0)) {
		if (a->cycleOnLastFrame) {
			a->paused = true;
			a->finished = true;
		} else if (wasFinished) {
			a->frame = a->reversed ? count - 1 : 0;
			a->justChangedFrame = true;
			fireEvents(a);
		} else {
			a->finished = true;
		}
	} else {
		a->frame += a->reversed ? -1 : 1;
		a->justChangedFrame = true;
		fireEvents(a);
	}
	if (a->justChangedFrame)
		a->delay = currentFrame(a)->duration;
}

void animatorPlayReversed(Animator* a)
{
	a->reversed = true;
	animatorSetFrame(a, a->set->anims[a->anim].frameCount - a->frame - 1);
	a->delay = currentFrame(a)->duration;
}

const char* animatorName(const Animator* a)
{
	return animString(a->set, a->set->anims[a->anim].name);
}

uint32_t animatorFrame(const Animator* a)
{
	return a->set->anims[a->anim].firstFrame + a->frame;
}

float animTimeUntilMessageIn(const AnimSet* set, int anim, const char* message)
{
	if (!set || anim < 0 || anim >= (int)set->hdr->animCount)
		return -1;
	const TanmAnim* an = &set->anims[anim];
	for (int f = 0; f < an->frameCount; f++) {
		const TanmFrame* fr = &set->frames[an->firstFrame + f];
		for (int i = 0; i < fr->msgCount; i++) {
			const TanmMsg* m = &set->msgs[fr->msgFirst + i];
			if (m->kind == TANM_MSG_EVENT && !strcmp(animString(set, m->data), message)) {
				float t = 0;
				for (int k = 0; k < f; k++)
					t += set->frames[an->firstFrame + k].duration;
				return t;
			}
		}
	}
	return -1;
}

float animTimeUntilMessage(const Animator* a, const char* message)
{
	return animTimeUntilMessageIn(a->set, a->anim, message);
}

float animCurrentDuration(const Animator* a)
{
	const TanmAnim* an = &a->set->anims[a->anim];
	float t = 0;
	for (int k = 0; k < an->frameCount; k++)
		t += a->set->frames[an->firstFrame + k].duration;
	return t;
}

int animMessageIndex(const Animator* a, int anim, const char* message, int startFrame, bool backwards)
{
	const TanmAnim* an = &a->set->anims[anim];
	if (backwards && startFrame > an->frameCount - 1)
		startFrame = an->frameCount - 1;
	for (int f = startFrame; backwards ? f >= 0 : f < an->frameCount; f += backwards ? -1 : 1) {
		const TanmFrame* fr = &a->set->frames[an->firstFrame + f];
		for (int i = 0; i < fr->msgCount; i++) {
			const TanmMsg* m = &a->set->msgs[fr->msgFirst + i];
			if (m->kind == TANM_MSG_EVENT && !strcmp(animString(a->set, m->data), message))
				return f;
		}
	}
	return -1;
}

float animDurationOf(const Animator* a, int anim)
{
	if (!a->set || anim < 0 || anim >= (int)a->set->hdr->animCount)
		return 0;
	const TanmAnim* an = &a->set->anims[anim];
	float t = 0;
	for (int k = 0; k < an->frameCount; k++)
		t += a->set->frames[an->firstFrame + k].duration;
	return t;
}

float animDurationUntil(const Animator* a, int anim, int lastFrame)
{
	if (!a->set || anim < 0 || anim >= (int)a->set->hdr->animCount)
		return 0;
	const TanmAnim* an = &a->set->anims[anim];
	int n = lastFrame < an->frameCount ? lastFrame : an->frameCount;
	float t = 0;
	for (int k = 0; k < n; k++)
		t += a->set->frames[an->firstFrame + k].duration;
	return t;
}
