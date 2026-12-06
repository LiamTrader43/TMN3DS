#include "story.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ending.h"
#include "save.h"
#include "viewers.h"
#include "worldmap.h"

bool storyRun(C3D_RenderTarget* top, FrontendChoice* choice)
{
	SaveGame* save = saveGet();
	int stage = 1, justCompleted = 0;
	bool intro = choice->storyNew, map = !choice->storyNew;
	if (!intro) // (Continue: no story intro; the one the menus loaded let go of)
		endingDestroy(frontendTakeIntro());
	if (!map) { // (a new story: saved from the start)
		save->storyDifficulty = choice->difficulty;
		saveWrite();
	}
	for (;;) {
		if (map) {
			int r = worldMapRun(top, choice, justCompleted, &stage);
			justCompleted = 0;
			if (r == WORLDMAP_QUIT)
				return false;
			if (r == WORLDMAP_LEAVE) { // (the map left: the character select, then the map again)
				r = frontendSelectHero(top, choice);
				if (r < 0)
					return false;
				if (r == 0)
					return true;
				continue;
			}
		}
		snprintf(save->lastStagePlayed, sizeof(save->lastStagePlayed), "Stage%02d", stage);
		saveWrite();
		char name[16];
		snprintf(name, sizeof(name), "Stage%02d", stage);
		GameStory gs = { .stage = stage, .intro = intro, .secrets = worldMapStageSecrets(name) };
		intro = false;
		gameRun(top, choice->animProject, choice->palette, choice->difficulty, &gs, NULL);
		switch (gs.ended) {
		case STORY_END_COMPLETED: // (GameInfo.HasJustCompletedCurrentLevel: the map reveals what a first completion unlocks)
			justCompleted = stage;
			map = true;
			break;
		case STORY_END_MAP:
			map = true;
			break;
		case STORY_END_RETRY:
			map = false;
			break;
		case STORY_END_SELECT_HERO: { // (the character select, then the world map)
			int r = frontendSelectHero(top, choice);
			if (r < 0)
				return false;
			if (r == 0)
				return true;
			map = true;
			break;
		}
		case STORY_END_MAIN_MENU:
			return true;
		default:
			return false;
		}
	}
}
