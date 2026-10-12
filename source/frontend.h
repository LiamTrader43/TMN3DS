// The game's front end before a stage: the title screen (MainMenu's TitleScreen state: the title art with its press
// any button prompt) and the character select (CharacterSelect: its intro, then the player's panel: the character
// up and down, its palette left and right, ready; the game starts on another accept). From menu/MainMenu.mnu,
// menu/CharacterSelect.mnu and menu/Frontend.txt (tools/pack_menu.py, tools/pack_frontend.py), sounds from
// sound/Menu.bnk. Drawn on the top screen.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "ending.h"

typedef struct {
	char animProject[24]; // the character's anim/Players/<folder> (its characters.bin entry's)
	int  palette;         // the palette (texture row) picked
	int  difficulty;      // the difficulty picked: 0 easy, 1 normal, 2 hard
} FrontendChoice;

// Runs the title screen, the difficulty select (cancelling it goes back to the title) and then the character select
// (cancelling it goes back to the difficulty select) until the player picks a character; false if the app is closing.
bool frontendRun(C3D_RenderTarget* top, FrontendChoice* out);

// The story intro frontendRun loaded with the menus (all its pictures in memory, NULL if there wasn't room for them
// alongside the menus'): the caller plays and destroys it.
Ending* frontendTakeIntro(void);

// The game over (GameOverMenu, one player in arcade), the stage gone: Continue? with continues left (using one:
// *continuesLeft goes down), else Game Over. 1: continue (the stage again), 0: the game's over (to the title), -1: the
// app is closing. Loads the menus' sound bank (and frees the banks after).
int frontendGameOver(C3D_RenderTarget* top, int* continuesLeft);
