// A co-op party over local wireless, as the front end's menus show it (NetworkManager's part of the game's
// MultiplayerDash and CharacterSelect): created by one 3DS, found and joined by another nearby, each member's hero and
// palette as it picks them, then the game they start together (viewers.h's GameCoop). The calls that take a while
// (creating, searching, joining, leaving) run on a thread of their own: the menus go on meanwhile.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "netplay.h"
#include "viewers.h"

#define PARTY_MAX       NET_MAX_PLAYERS
#define PARTY_MAX_FOUND 8
#define PARTY_NAME      32

// NetworkManager's Creating, Joining, IsConnected
enum { PARTY_OFFLINE, PARTY_CREATING, PARTY_JOINING, PARTY_ONLINE };

// Something to tell the player (the game's popups), once
enum {
	PARTY_NOTE_NONE,
	PARTY_NOTE_DISCONNECTED, // mnuNetworkDisconnected: the other 3DS gone, or the wireless
	PARTY_NOTE_LEFT,         // (the port's: the other player left; the game's goes on without them)
	PARTY_NOTE_KICKED,       // mnuNetworkKickedFromGame
	PARTY_NOTE_FULL,         // mnuNetworkGameFull
	PARTY_NOTE_VERSION,      // (the port's: the other 3DS's app or game data isn't the same)
	PARTY_NOTE_WIRELESS,     // (the port's: the wireless can't start)
	PARTY_NOTE_DESYNC,       // (the port's: the two games went different ways)
};

// A member, player 0 the host (GamePlayerInfo: NetInfo.DisplayName, SelectedCharacter, SelectedPalette; and its panel's
// CurrentSelection, IsRemotePaletteSelected). Heroes are the front end's characters' numbers, the same on both 3DSes
// (their data is).
typedef struct {
	bool here;
	char name[PARTY_NAME];
	int  hero;     // the one its panel shows
	int  selected; // the one it's picked (-1: none yet)
	int  palette;
	bool ready;    // its palette picked too
} PartyMember;

// A party found nearby (LobbyInfo)
typedef struct {
	char name[PARTY_NAME]; // its host's
	int  difficulty, members;
	int  hero[PARTY_MAX], palette[PARTY_MAX]; // each member's picked hero (-1: none)
	bool playing;  // (its game's started)
	bool same;     // the same version of the app and the same game data as ours
} PartyFound;

// `hash`: the game data's and the characters' (the front end's), both 3DSes' to be the same
void partySetData(uint32_t hash);
int  partyState(void);
bool partyIsHost(void);              // (offline too: this 3DS's player is player 0)
int  partyLocal(void);               // this 3DS's player
int  partyCount(void);               // the members (PlayerManager.Players)
const PartyMember* partyMember(int player);

void partyCreate(int difficulty);    // NetworkManager.HostGame
void partySearch(void);              // FindGames: the parties nearby, once (partySearching until it's done)
bool partySearching(void);
int  partyFoundCount(void);
const PartyFound* partyFoundAt(int i);
void partySearchEnd(void);           // the search's list left: the wireless off again
bool partyJoin(int i);               // JoinGame (false: it can't be, its note given)
void partyLeave(void);               // Disconnect (a creation or a join under way given up)
void partyKick(void);                // KickPlayer: the host's, the other member

// This 3DS's player as its panel has it (sent on every update)
void partySetOwn(int hero, int selected, int palette, bool ready, const PlayerControls* controls);
// Once a frame in the menus: the other's news, ours sent
void partyUpdate(void);
int  partyTakeNote(void);            // (PARTY_NOTE_*)
void partyGiveNote(int note);        // (a game's end to tell about, in the menus after it)
int  partyDifficulty(void);          // the party's game's (the host's)

// The host's start (everyone ready): the other told; partyStarted once it's answered. A guest's: once the host's told it.
// Then the game: every player's hero and palette, the seed, the link.
void partyStart(bool disableShake);
bool partyStarting(void);
bool partyStarted(void);
typedef struct {
	int            local, difficulty;
	int            hero[PARTY_MAX], palette[PARTY_MAX];
	PlayerControls controls[PARTY_MAX];
	bool           disableShake;
	uint32_t       seed;
} PartyGame;
const PartyGame* partyGame(void);
extern GameCoop gPartyCoop; // the same as gameRun takes it (the front end's, as it ends: the heroes' folders)

// The app closing: everything ended, waited for
void partyExit(void);
