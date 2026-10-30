#include "save.h"

#include <stdio.h>
#include <string.h>

#include "data.h"

#define SAVE_PATH    TMN_DATA_ROOT "story.sav"
#define SAVE_VERSION 1

static SaveGame gSave;
static bool     gLoaded;

void saveResetStory(SaveGame* s)
{
	s->levelCount = 0;
	memset(s->levels, 0, sizeof(s->levels));
	memset(s->lastStagePlayed, 0, sizeof(s->lastStagePlayed));
	memset(&s->lastVisitedWaypoint, 0, sizeof(s->lastVisitedWaypoint));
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
	saveReset(&gSave);
	FILE* f = fopen(SAVE_PATH, "rb");
	if (!f)
		return &gSave;
	SaveGame s;
	bool ok = fread(&s, 1, sizeof(s), f) == sizeof(s) && !memcmp(s.magic, "TSAV", 4) && s.version == SAVE_VERSION &&
	          s.heroCount >= 0 && s.heroCount <= SAVE_MAX_HEROES && s.levelCount >= 0 && s.levelCount <= SAVE_MAX_LEVELS;
	fclose(f);
	if (ok)
		gSave = s;
	return &gSave;
}

bool saveWrite(void)
{
	SaveGame* s = saveGet();
	FILE* f = fopen(SAVE_PATH, "wb");
	if (!f)
		return false;
	bool ok = fwrite(s, 1, sizeof(*s), f) == sizeof(*s);
	return fclose(f) == 0 && ok;
}

SaveHero* saveHero(SaveGame* s, const char* name)
{
	for (int i = 0; i < s->heroCount; i++)
		if (!strncmp(s->heroes[i].name, name, SAVE_NAME_LEN - 1))
			return &s->heroes[i];
	if (s->heroCount >= SAVE_MAX_HEROES)
		return NULL;
	SaveHero* h = &s->heroes[s->heroCount++];
	memset(h, 0, sizeof(*h));
	snprintf(h->name, sizeof(h->name), "%s", name);
	return h;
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
