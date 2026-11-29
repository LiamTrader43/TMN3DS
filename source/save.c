#include "save.h"
#include "crash.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <3ds.h>

#include "data.h"

// The save, and the new one written beside it before it takes its place: power lost or the app closed while saving
// leaves the old save or the new one whole. Each ends with its CRC-32 (the first saves had none: still read).
#define SAVE_PATH     TMN_DATA_ROOT "story.sav"
#define SAVE_TMP_PATH TMN_DATA_ROOT "story.sav.tmp"
#define SAVE_VERSION  4
// (version 1's: the save without the side missions; version 2's: without the achievements; version 3's: without
// survival)
#define SAVE_V1_SIZE  offsetof(SaveGame, revealedCameoCount)
#define SAVE_V2_SIZE  offsetof(SaveGame, achievements)
#define SAVE_V3_SIZE  offsetof(SaveGame, highestSurvivalLevel)

static SaveGame gSave;
static bool     gLoaded;

// CRC-32 (the zlib one)
static uint32_t crc32(const void* data, size_t size)
{
	const uint8_t* p = data;
	uint32_t c = 0xFFFFFFFFu;
	for (size_t i = 0; i < size; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
	}
	return ~c;
}

// A save file read whole into *s and checked: its version's size (a version 1 save's, without the side missions:
// theirs then fresh, none done; a version 2 save's, without the achievements: all locked, the stats 0; a version 3
// save's, without survival: no crystals, no level reached), its CRC-32 after it (or with `crcNeeded` false none at all:
// the first saves'); false
// if it isn't there or isn't whole (*s then holds whatever was read). (Read in place: a SaveGame is too big for a
// second copy on the 3DS's 32 KB stack.)
static bool readSave(const char* path, SaveGame* s, bool crcNeeded)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	memset(s, 0, sizeof(*s));
	uint32_t crc = 0;
	const size_t head = offsetof(SaveGame, storyDifficulty);
	bool ok = fread(s, 1, head, f) == head && !memcmp(s->magic, "TSAV", 4) &&
	          s->version >= 1 && s->version <= SAVE_VERSION;
	size_t size = !ok ? sizeof(*s) : s->version == 1 ? SAVE_V1_SIZE : s->version == 2 ? SAVE_V2_SIZE
	            : s->version == 3 ? SAVE_V3_SIZE : sizeof(*s);
	ok = ok && fread((uint8_t*)s + head, 1, size - head, f) == size - head;
	size_t crcSize = ok ? fread(&crc, 1, sizeof(crc), f) : 0;
	ok = ok && fgetc(f) == EOF;
	fclose(f);
	ok = ok && (crcSize == sizeof(crc) ? crc == crc32(s, size) : crcSize == 0 && !crcNeeded);
	s->version = SAVE_VERSION;
	return ok && s->heroCount >= 0 && s->heroCount <= SAVE_MAX_HEROES && s->levelCount >= 0 &&
	       s->levelCount <= SAVE_MAX_LEVELS && s->revealedCameoCount <= SAVE_MAX_IDS &&
	       s->completedSideCount <= SAVE_MAX_IDS && s->redeemableCount <= SAVE_MAX_IDS;
}

// The new save in the old one's place (the SD card's rename doesn't replace a file)
static bool replaceSave(void)
{
	remove(SAVE_PATH);
	return rename(SAVE_TMP_PATH, SAVE_PATH) == 0;
}

void saveResetStory(SaveGame* s)
{
	s->levelCount = 0;
	memset(s->levels, 0, sizeof(s->levels));
	memset(s->lastStagePlayed, 0, sizeof(s->lastStagePlayed));
	memset(&s->lastVisitedWaypoint, 0, sizeof(s->lastVisitedWaypoint));
	s->revealedCameoCount = s->completedSideCount = s->redeemableCount = 0;
	memset(s->revealedCameos, 0, sizeof(s->revealedCameos));
	memset(s->completedSide, 0, sizeof(s->completedSide));
	memset(s->redeemable, 0, sizeof(s->redeemable));
	s->storyDifficulty = 1; // (Difficulty.Normal)
}

void saveResetHeroes(SaveGame* s)
{
	for (int i = 0; i < s->heroCount; i++) {
		s->heroes[i].score = 0;
		s->heroes[i].powerLevel = 0;
		s->heroes[i].endingViewed = 0;
	}
}

static void saveReset(SaveGame* s)
{
	memset(s, 0, sizeof(*s));
	memcpy(s->magic, "TSAV", 4);
	s->version = SAVE_VERSION;
	saveResetStory(s);
}

SaveGame* saveGet(void)
{
	if (gLoaded)
		return &gSave;
	gLoaded = true;
	// (a whole new save still beside the old one, its swap cut off: the newest, put in its place now; else the save;
	// else a fresh one)
	if (readSave(SAVE_TMP_PATH, &gSave, true))
		replaceSave();
	else if (!readSave(SAVE_PATH, &gSave, false))
		saveReset(&gSave);
	return &gSave;
}

// (a write going on, and one made since saveWasWriting last looked: set by whichever thread writes)
static volatile bool gWritingNow, gWroteSince;

bool saveWasWriting(void)
{
	bool w = gWroteSince || gWritingNow;
	gWroteSince = false;
	return w;
}

static bool writeSaveFile(const SaveGame* s);

// A save written out (the new one beside the old, then in its place)
static bool writeSave(const SaveGame* s)
{
	gWritingNow = gWroteSince = true;
	bool ok = writeSaveFile(s);
	gWritingNow = false;
	return ok;
}

static bool writeSaveFile(const SaveGame* s)
{
	FILE* f = fopen(SAVE_TMP_PATH, "wb");
	if (!f)
		return false;
	uint32_t crc = crc32(s, sizeof(*s));
	bool ok = fwrite(s, 1, sizeof(*s), f) == sizeof(*s) && fwrite(&crc, 1, sizeof(crc), f) == sizeof(crc);
	ok = fclose(f) == 0 && ok;
	if (!ok) { // (the old save kept)
		remove(SAVE_TMP_PATH);
		return false;
	}
	return replaceSave();
}

// The background writer (SaveSystem's: a save requested during play is written by its own thread, the game going on):
// the save as it was asked for (a copy), written by a thread of lower priority than the game's, which runs while the
// game's waits for the screen. The file is one writer's at a time; a write asked for later supersedes one not begun.
static Thread     gWriter;
static LightEvent gWriteAsked;
static LightLock  gCopyLock, gFileLock;
static SaveGame   gCopy, gWriting; // (the one asked for, the one being written: too big for a stack)
static bool       gCopyPending;

static void writerMain(void* arg)
{
	(void)arg;
	crashCatch("save writer");
	for (;;) {
		LightEvent_Wait(&gWriteAsked);
		LightLock_Lock(&gFileLock);
		LightLock_Lock(&gCopyLock);
		bool pending = gCopyPending;
		if (pending)
			gWriting = gCopy;
		gCopyPending = false;
		LightLock_Unlock(&gCopyLock);
		if (pending)
			writeSave(&gWriting);
		LightLock_Unlock(&gFileLock);
	}
}

void saveWriteLater(void)
{
	if (!gWriter) {
		LightEvent_Init(&gWriteAsked, RESET_ONESHOT);
		LightLock_Init(&gCopyLock);
		LightLock_Init(&gFileLock);
		s32 prio = 0x30;
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		gWriter = threadCreate(writerMain, NULL, 16 * 1024, prio + 1, -1, true);
		if (!gWriter) { // (no thread: written now)
			saveWrite();
			return;
		}
	}
	LightLock_Lock(&gCopyLock);
	gCopy = *saveGet();
	gCopyPending = true;
	LightLock_Unlock(&gCopyLock);
	LightEvent_Signal(&gWriteAsked);
}

bool saveWrite(void)
{
	if (!gWriter)
		return writeSave(saveGet());
	// (the writer's write finished first; one it hasn't begun is this one's to make)
	LightLock_Lock(&gFileLock);
	LightLock_Lock(&gCopyLock);
	gCopyPending = false;
	LightLock_Unlock(&gCopyLock);
	bool ok = writeSave(saveGet());
	LightLock_Unlock(&gFileLock);
	return ok;
}

SaveHero* saveHero(SaveGame* s, const char* name)
{
	for (int i = 0; i < s->heroCount; i++)
		if (!strncmp(s->heroes[i].name, name, SAVE_NAME_LEN - 1))
			return &s->heroes[i];
	if (s->heroCount >= SAVE_MAX_HEROES)
		return NULL;
	memset(s->survivalCrystals[s->heroCount], 0, sizeof(s->survivalCrystals[0]));
	SaveHero* h = &s->heroes[s->heroCount++];
	memset(h, 0, sizeof(*h));
	snprintf(h->name, sizeof(h->name), "%s", name);
	return h;
}

uint8_t* saveHeroCrystals(SaveGame* s, const char* name)
{
	SaveHero* h = saveHero(s, name);
	return h ? s->survivalCrystals[h - s->heroes] : NULL;
}

int saveHeroCrystalTotal(SaveGame* s, const char* name)
{
	const uint8_t* c = saveHeroCrystals(s, name);
	int n = 0;
	for (int i = 0; c && i < SAVE_SURVIVAL_DIMENSIONS; i++)
		n += c[i];
	return n;
}

SaveLevelInfo* saveLevelInfo(SaveGame* s, const char* stage)
{
	for (int i = 0; i < s->levelCount; i++)
		if (!strncmp(s->levels[i].stage, stage, SAVE_NAME_LEN - 1))
			return &s->levels[i];
	return NULL;
}

SaveLevelInfo* saveLevelInfoOrCreate(SaveGame* s, const char* stage)
{
	SaveLevelInfo* l = saveLevelInfo(s, stage);
	if (l || s->levelCount >= SAVE_MAX_LEVELS)
		return l;
	l = &s->levels[s->levelCount++];
	memset(l, 0, sizeof(*l));
	snprintf(l->stage, sizeof(l->stage), "%s", stage);
	l->bestTime = -1; // (SaveGame.INVALID_TIME)
	return l;
}

bool saveHasGuid(const SaveGuid* list, int count, const SaveGuid* g)
{
	for (int i = 0; i < count; i++)
		if (!memcmp(&list[i], g, sizeof(*g)))
			return true;
	return false;
}

bool saveAddGuid(SaveGuid* list, uint8_t* count, const SaveGuid* g)
{
	if (saveHasGuid(list, *count, g) || *count >= SAVE_MAX_IDS)
		return false;
	list[(*count)++] = *g;
	return true;
}

void saveRemoveGuid(SaveGuid* list, uint8_t* count, const SaveGuid* g)
{
	for (int i = 0; i < *count; i++)
		if (!memcmp(&list[i], g, sizeof(*g))) {
			memmove(&list[i], &list[i + 1], sizeof(*g) * (size_t)(*count - i - 1));
			(*count)--;
			return;
		}
}
