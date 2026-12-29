#include "story.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ending.h"
#include "party.h"
#include "playlog.h"
#include "save.h"
#include "viewers.h"
#include "worldmap.h"

#define MAP_SESSION 0x40000000u // (the world map's lockstep sessions: none a stage load's number)

// The story from the map (FROM_MAP; `completed`: the stage just completed, the map's reveals for it), a stage
// (FROM_STAGE: `stage`, as the map picked it) or the character select (FROM_SELECT: the map left), until it goes back to
// the main menu (true) or the app closes (false)
enum { FROM_MAP, FROM_STAGE, FROM_SELECT };
static bool storyLoop(C3D_RenderTarget* top, FrontendChoice* choice, int from, int stage, bool intro, int completed);
static bool storyGoCoop(C3D_RenderTarget* top, FrontendChoice* choice, const GameStory* done);

// The character select (the map left, the game over's Select Hero), then the map: 1 the map, 0 the menus, -1 the app
// closing. This 3DS's own party kept through the story (WorldMap's lobby): the party's character select instead, the
// front end's (CharacterSelect's context, the lobby still there): 0, choice->characterSelect set
static int selectHero(C3D_RenderTarget* top, FrontendChoice* choice)
{
	if (partyIsHost() && partyState() != PARTY_OFFLINE) {
		choice->characterSelect = true;
		choice->story = true;
		choice->storyNew = false;
		return 0;
	}
	return frontendSelectHero(top, choice);
}

bool storyRun(C3D_RenderTarget* top, FrontendChoice* choice)
{
	SaveGame* save = saveGet();
	bool intro = choice->storyNew;
	frontendStoryStarted();
	if (!intro) // (Continue: no story intro; the one the menus loaded let go of)
		endingDestroy(frontendTakeIntro());
	else { // (a new story: saved from the start)
		save->storyDifficulty = choice->difficulty;
		saveWrite();
	}
	return storyLoop(top, choice, intro ? FROM_STAGE : FROM_MAP, 1, intro, 0);
}

static bool storyLoop(C3D_RenderTarget* top, FrontendChoice* choice, int from, int stage, bool intro, int completed)
{
	SaveGame* save = saveGet();
	int justCompleted = completed;
	bool map = from == FROM_MAP;
	if (from == FROM_SELECT) { // (the map left: the character select, then the map again)
		int r = selectHero(top, choice);
		if (r <= 0)
			return r == 0;
		map = true;
	}
	for (;;) {
		if (map) {
			int r = worldMapRun(top, choice, justCompleted, &stage);
			justCompleted = 0;
			if (r == WORLDMAP_QUIT)
				return false;
			if (r == WORLDMAP_PARTY) { // (a party of two made on the map: the party's character select, its host's mode)
				choice->characterSelect = true;
				choice->story = partyIsHost() || partyIsStory();
				choice->storyNew = false;
				return true;
			}
			if (r == WORLDMAP_LEAVE) { // (the map left: the character select, then the map again)
				r = selectHero(top, choice);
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
		if (gs.openedCoop) // (a player joined it: the story in step from here)
			return storyGoCoop(top, choice, &gs);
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
			int r = selectHero(top, choice);
			if (r < 0)
				return false;
			if (r == 0)
				return true;
			map = true;
			break;
		}
		case STORY_END_MAIN_MENU: // (GameOverMenu's, MainHUD's: NetworkManager.Disconnect, a party kept through the story gone)
			if (partyState() != PARTY_OFFLINE)
				partyLeave();
			return true;
		default:
			return false;
		}
	}
}

// The co-op story's loop: the world map in step and its stages (map: from the map; else the stage, `stage`), until the
// party's game ends; `done`: a stage just played (a solo one a player joined), what follows it first
// This 3DS's player's hero as the co-op game has it now (one picked on the map, or in a stage it joined as it went) its
// own choice too: its story goes on with it should it go on alone
static void choiceFromCoop(FrontendChoice* choice, const GameCoop* coop)
{
	snprintf(choice->animProject, sizeof(choice->animProject), "%s", coop->animProject[coop->local]);
	choice->palette = coop->palette[coop->local];
}

static bool coopStoryLoop(C3D_RenderTarget* top, FrontendChoice* choice, GameCoop* coop, SaveGame* host, bool map, bool intro,
                          int stage, const GameStory* done)
{
	worldMapUseSave(host);
	int justCompleted = 0;
	bool alive = true, alone = false;
	GameStory gs = { 0 };
	if (done)
		gs = *done;
	for (;;) {
		if (!done) {
			if (map) {
				// (this 3DS's player's hero as the game has it now: one picked in a stage it joined as it went; none yet:
				// it picks it on the map, the host's in its place till then)
				choiceFromCoop(choice, coop);
				worldMapSetCoop(coop, MAP_SESSION + coop->mapVisits++, coop->local);
				int r = worldMapRun(top, choice, justCompleted, &stage);
				choiceFromCoop(choice, coop); // (one picked on the map since)
				alone = worldMapCoopAlone();
				worldMapSetCoop(NULL, 0, 0);
				justCompleted = 0;
				if (r == WORLDMAP_COOP_END && coop->ended == COOP_END_QUIT && coop->left) {
					// (the host gone from the map: this player's own story, on its own map, alone)
					coop->ended = COOP_END_ALONE;
					worldMapUseSave(NULL);
					partyLeave();
					return storyLoop(top, choice, FROM_MAP, stage, false, 0);
				}
				if (r == WORLDMAP_COOP_END)
					break;
				if (r == WORLDMAP_QUIT) {
					coop->ended = COOP_END_QUIT;
					alive = false;
					break;
				}
				if (r == WORLDMAP_LEFT_PARTY) { // (this 3DS's player left the map: its own character select, alone)
					coop->ended = COOP_END_SELECT_HERO;
					coop->players = 1;
					break;
				}
				if (alone) { // (the other player left the map: this story goes on alone, the party open to another)
					coop->ended = COOP_END_ALONE;
					worldMapUseSave(NULL);
					if (r == WORLDMAP_PARTY) { // (another joined it on the map, alone: the party's character select)
						choice->characterSelect = true;
						choice->story = true;
						choice->storyNew = false;
						return true;
					}
					return storyLoop(top, choice, r == WORLDMAP_LEAVE ? FROM_SELECT : FROM_STAGE, stage, false, 0);
				}
				if (r == WORLDMAP_LEAVE) { // (the host's B on the map: everyone to the party's character select)
					coop->ended = COOP_END_SELECT_HERO;
					break;
				}
			}
			snprintf(host->lastStagePlayed, sizeof(host->lastStagePlayed), "Stage%02d", stage);
			if (host == saveGet())
				saveWrite();
			char name[16];
			snprintf(name, sizeof(name), "Stage%02d", stage);
			gs = (GameStory){ .stage = stage, .intro = intro, .secrets = worldMapStageSecrets(name) };
			intro = false;
			coop->stage = stage;
			gameRun(top, choice->animProject, choice->palette, coop->difficulty, &gs, coop);
			choiceFromCoop(choice, coop); // (one picked in the stage, joining it as it went)
		}
		done = NULL;
		if (coop->left && (coop->ended == COOP_END_QUIT || coop->ended == COOP_END_MENU) &&
		    (gs.ended == STORY_END_COMPLETED || gs.ended == STORY_END_MAP || gs.ended == STORY_END_RETRY ||
		     gs.ended == STORY_END_SELECT_HERO)) {
			// (the other player left the game during the stage: this player's story goes on alone from its end; the host's
			// party open to another)
			coop->ended = COOP_END_ALONE;
			worldMapUseSave(NULL);
			if (coop->local == 0)
				partyAlone();
			else
				partyLeave();
			int from = gs.ended == STORY_END_RETRY ? FROM_STAGE : gs.ended == STORY_END_SELECT_HERO ? FROM_SELECT : FROM_MAP;
			return storyLoop(top, choice, from, stage, false, gs.ended == STORY_END_COMPLETED ? stage : 0);
		}
		if (coop->ended != COOP_END_QUIT && coop->ended != COOP_END_MENU && coop->ended != COOP_END_TITLE)
			break; // (the other 3DS gone, out of step, or this one gave up)
		if (gs.ended == STORY_END_QUIT) {
			alive = false;
			break;
		}
		if (gs.ended == STORY_END_MAIN_MENU) {
			coop->ended = COOP_END_MENU;
			break;
		}
		if (gs.ended == STORY_END_SELECT_HERO) { // (the game over's Select Hero: the party's character select)
			coop->ended = COOP_END_SELECT_HERO;
			break;
		}
		map = gs.ended != STORY_END_RETRY; // (Retry: the stage again; else the map)
		if (gs.ended == STORY_END_COMPLETED)
			justCompleted = stage;
	}
	worldMapUseSave(NULL);
	return alive;
}

bool storyRunCoop(C3D_RenderTarget* top, FrontendChoice* choice, GameCoop* coop)
{
	// (the map the host's save's, on every 3DS: WorldMap's NetworkedHostPlayer.Save; on the other 3DS the copy of it)
	SaveGame* host = coop->local == 0 ? saveGet() : coop->saves[0];
	if (!host) {
		coop->ended = COOP_END_LOST;
		return true;
	}
	// (this 3DS's player's hero: its own story, should it go on alone)
	choiceFromCoop(choice, coop);
	choice->difficulty = coop->difficulty;
	// (a new story: CharacterSelect.StartLevel, its intro and first stage, the story intro in step on every 3DS; joining
	// the host's game as it goes: its stage; else the world map)
	bool intro = coop->storyNew && !coop->joining, map = !coop->storyNew && !coop->joining;
	frontendStoryStarted();
	playlogNote("co-op story: %s, player %d", coop->joining ? "joining a stage" : coop->storyNew ? "a new story" : "the map",
	            coop->local);
	if (intro) {
		host->storyDifficulty = coop->difficulty;
		if (host == saveGet())
			saveWrite();
	}
	if (!coop->joining)
		coop->mapVisits = 0;
	return coopStoryLoop(top, choice, coop, host, map, intro, coop->joining ? coop->stage : 1, NULL);
}

// A stage this 3DS played alone, a player joining it from its party (made in its pause, on the map, or kept from the
// character select): the story in step from the stage's end, this 3DS the host (its save the map's). Then, as a party's
// game started in the character select ends (main.c): Select Hero with both still there, the party's character select;
// the story gone on alone to the party's character select, the party kept; else the party's over (the main menu)
static bool storyGoCoop(C3D_RenderTarget* top, FrontendChoice* choice, const GameStory* done)
{
	GameCoop* coop = done->openedCoop;
	playlogNote("co-op story: a player joined stage %d, the story goes on in step", done->stage);
	bool alive = coopStoryLoop(top, choice, coop, saveGet(), true, false, done->stage, done);
	playlogNote("co-op: the game's over (%d), %d players, the party %d", coop->ended, coop->players, partyState());
	if (alive && coop->ended == COOP_END_SELECT_HERO) {
		if (coop->players > 1 && partyState() == PARTY_ONLINE)
			partyRestart();
		else
			partyLeave();
		choice->characterSelect = true;
		choice->story = true;
		choice->storyNew = false;
		return true;
	}
	if (!(alive && coop->ended == COOP_END_ALONE && choice->characterSelect && partyState() != PARTY_OFFLINE))
		partyLeave();
	return alive;
}
