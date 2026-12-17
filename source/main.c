// TMN3DS: Shredder's Revenge engine reimplementation for the New Nintendo 3DS.
// For now the app is a menu of a movement test and debug viewers for the converted game data.
#include <3ds.h>
#include <citro2d.h>
#include <malloc.h>
#include <stdio.h>

#include "achievements.h"
#include "audio.h"
#include "crash.h"
#include "data.h"
#include "frontend.h"
#include "cooptest.h"
#include "party.h"
#include "playlog.h"
#include "pal.h"
#include "save.h"
#include "saveicon.h"
#include "stage.h"
#include "story.h"
#include "viewers.h"

// Memory split: libctru's default caps the linear heap (where textures live) at 32 MB, too little for a
// stage's sheets plus a character's. Fixing the regular heap's size instead hands everything else to the
// linear heap. The regular heap holds file data (the stage files, their heightmaps kept as strips: well under 1 MB) and
// the animation sets' data. An app given less memory (an Old 3DS: 80 MB at most, a New 3DS 124) gets SMALL_HEAP_SIZE.
#define HEAP_SIZE       (16 * 1024 * 1024)
// (every stage of every character loaded in turn, 2026-10-27: 8.8 MB in use at most, the heap 11.1 MB at its biggest)
#define SMALL_HEAP_SIZE (12 * 1024 * 1024)
#define BIG_MEMORY      (100 * 1024 * 1024)

extern char* fake_heap_start;
extern char* fake_heap_end;
extern u32   __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;

// libctru 2.7's __system_allocateHeaps (its weak one replaced), the heap's size chosen by the memory there is
void __system_allocateHeaps(void)
{
	Handle reslimit = 0;
	if (R_FAILED(svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE)))
		svcBreak(USERBREAK_PANIC);
	ResourceLimitType type = RESLIMIT_COMMIT;
	s64 maxCommit = 0, currentCommit = 0;
	svcGetResourceLimitLimitValues(&maxCommit, reslimit, &type, 1);
	svcGetResourceLimitCurrentValues(&currentCommit, reslimit, &type, 1);
	svcCloseHandle(reslimit);
	u32 remaining = (u32)(maxCommit - currentCommit) & ~0xFFF;
	__ctru_heap_size = remaining > BIG_MEMORY ? HEAP_SIZE : SMALL_HEAP_SIZE;
	if (__ctru_heap_size > remaining)
		svcBreak(USERBREAK_PANIC);
	__ctru_linear_heap_size = remaining - __ctru_heap_size;
	if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0, __ctru_heap_size, MEMOP_ALLOC,
	                              MEMPERM_READ | MEMPERM_WRITE)))
		svcBreak(USERBREAK_PANIC);
	if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0, 0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
	                              MEMPERM_READ | MEMPERM_WRITE)))
		svcBreak(USERBREAK_PANIC);
	mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
	fake_heap_start = (char*)__ctru_heap;
	fake_heap_end = fake_heap_start + __ctru_heap_size;
}

static void printMenu(void)
{
	consoleClear();
	printf("TMN3DS\n\n");
	printf("  A      Play (title screen)\n");
	printf("  X      Stage viewer\n");
	printf("  B      Animation viewer\n");
	printf("  START  Exit\n\n");
	printf("Data is read from\n" TMN_DATA_ROOT "\n\n");
	dataPrintMemoryFree();
	printf("\n");
}

// The title screen and the game from it, over and over (the game over or the credits: the title screen again); false
// when the main menu's Exit was picked (the app closes)
static bool play(C3D_RenderTarget* top)
{
	FrontendChoice choice = { 0 };
	while (frontendRun(top, &choice)) {
		if (choice.coop) { // (a party's game; then the party's over: the title, or the main menu with what happened)
			GameCoop game = gPartyCoop;
			if (choice.survival) { // (survival's: the run, its results, in step)
				GameSurvival run = { .skipToLevel = game.skipToLevel };
				if (!gameSurvival(top, NULL, 0, &run, &game))
					game.ended = COOP_END_QUIT;
				if (game.ended == COOP_END_MENU) // (Abandon, Leave, Quit Run: survival's main menu, not the title)
					choice.mainMenu = true;
			} else if (choice.story) { // (story mode's: the world map and its stages, in step)
				if (!storyRunCoop(top, &choice, &game))
					game.ended = COOP_END_QUIT;
			} else
				gameRun(top, NULL, 0, 0, NULL, &game);
			// (story: the party back to its character select, both 3DSes in it still: the map left, the game over's
			// Select Hero)
			playlogNote("co-op: the game's over (%d), %d players, the party %d", game.ended, game.players, partyState());
			if (game.ended == COOP_END_SELECT_HERO && game.players > 1 && partyState() == PARTY_ONLINE) {
				partyRestart();
				choice.characterSelect = true;
				choice.storyNew = false;
				continue;
			}
			// (the story gone on alone, then to a party's character select (this 3DS's party kept, or one joined on the
			// map): the party kept)
			if (game.ended == COOP_END_ALONE && choice.characterSelect && partyState() != PARTY_OFFLINE)
				continue;
			partyLeave();
			if (game.ended == COOP_END_QUIT)
				break;
			if (game.ended == COOP_END_SELECT_HERO) { // (this 3DS's player left the map: its own character select)
				choice.characterSelect = true;
				choice.storyNew = false;
				continue;
			}
			if (game.ended == COOP_END_ALONE) // (the story went on alone, then to the menus)
				continue;
			if (game.ended == COOP_END_LEFT || game.ended == COOP_END_LOST || game.ended == COOP_END_DESYNC) {
				partyGiveNote(game.ended == COOP_END_DESYNC ? PARTY_NOTE_DESYNC : game.ended == COOP_END_LEFT ? PARTY_NOTE_LEFT : PARTY_NOTE_DISCONNECTED);
				choice.mainMenu = true;
			} else if (game.ended == COOP_END_GAVE_UP) {
				choice.mainMenu = true;
			} else if (game.ended == COOP_END_CLOSED) {
				partyGiveNote(PARTY_NOTE_CLOSED);
				choice.mainMenu = true;
			}
			continue;
		}
		if (choice.howToPlay) { // (the How To Play's context, then the character select's, or the main menu's)
			if (!gameHowToPlay(top, choice.difficulty, choice.story))
				break;
			if (choice.howToPlayToMenu)
				choice.mainMenu = true;
			else
				choice.characterSelect = true;
			continue;
		}
		if (choice.survival) { // (the run, its results; then the character select again, or the main menu)
			GameSurvival run = { .skipToLevel = choice.skipToLevel };
			if (!gameSurvival(top, choice.animProject, choice.palette, &run, NULL))
				break;
			if (run.ended == SURVIVAL_END_TRY_AGAIN)
				choice.characterSelect = true;
			else if (run.ended != SURVIVAL_END_TITLE) // (Quit Run: the title)
				choice.mainMenu = true;
			continue;
		}
		if (choice.story ? !storyRun(top, &choice)
		                 : !gameRun(top, choice.animProject, choice.palette, choice.difficulty, NULL, NULL))
			break;
	}
	return !choice.exitGame;
}

int main(void)
{
	// New 3DS: run at 804 MHz with the L2 cache (homebrew otherwise gets the old model's 268 MHz). No effect on an
	// old 3DS.
	osSetSpeedupEnable(true);
	crashCatch("main"); // (a crash's report in crash.txt)
#ifdef PERF_LOG
	mallopt(M_TRIM_THRESHOLD, 0x7FFFFFFF); // (the heap never given back: the playtest log's report shows its peak)
#endif
	gfxInitDefault();
	// (with the stereoscopic 3D built in, twice the defaults: a stage's frame in 3D is drawn once for each eye, in one
	// frame)
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * (STEREO_3D_ON ? 2 : 1));
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS * (STEREO_3D_ON ? 2 : 1));
	C2D_Prepare();
	palInit(); // (the index sheets' palettes: measured on this GPU)
	consoleInit(GFX_BOTTOM, NULL);
	C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	saveIconInit(top); // (ContextManager.Init's SavingHUD)

	frontendLoadSettings(); // (the options' volumes and shaking, as last saved)
#ifdef SURVIVAL_TEST
	audioSetVolumes(0, 0, 0, 0); // (the self-running test: silent)
#endif
	achievementsBind(saveGet()); // (AchievementManager.Init: the achievements and stats in the save)
#ifdef COOP_SELFTEST
	coopSelfTest(top); // (the self-test build: straight into its game, then closing)
	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
#endif
	// (the logos and the opening video, then straight into the title screen: frontendRun's first time; leaving it shows
	// this menu)
	bool closing = !play(top);
	if (!closing)
		printMenu();
	while (!closing && aptMainLoop()) {
		hidScanInput();
		u32 down = hidKeysDown();
		if (down & KEY_START)
			break;
		if (down & (KEY_A | KEY_B | KEY_X)) {
			if (down & KEY_A) {
				if (!play(top))
					break;
			} else if (down & KEY_X)
				stageViewerRun(top);
			else
				animViewerRun(top);
			printMenu();
		}

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C3D_FrameEnd(0);
	}
	partyExit();

	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
}
