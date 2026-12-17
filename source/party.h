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
// The party's mode (GameInfo.GameMode: the host's character select's)
enum { PARTY_ARCADE, PARTY_STORY, PARTY_SURVIVAL };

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
	PARTY_NOTE_CLOSED,       // (the port's: the host's game can't be joined any more, a survival run past its waves')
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
	bool joinable; // (playing, a place free: another 3DS can join the game as it goes)
	bool same;     // the same version of the app and the same game data as ours
	bool story;    // its mode: story mode's
	int  mode;     // PARTY_ARCADE, PARTY_STORY, PARTY_SURVIVAL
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
	bool           storyNew; // (story) the host's: a new story
	int            skipToLevel;   // (survival) the host's dimension skip (SurvivalInfo.SkipToLevel; 0 none)
	bool           survivalIntro; // (survival) the host's: its story intro first (GameInfo.HasSeenSurvivalIntro)
	// (joining the host's game as it goes) the stage it's on and the lockstep's next number there; story mode's world map
	// visits so far (its lockstep's numbers go on from them)
	bool           joining;
	int            stage;
	uint32_t       session, mapVisits;
} PartyGame;
const PartyGame* partyGame(void);
// Story mode's party (the host's mode, its character select's; a guest's the host's): each 3DS's save goes to the other
// (PlayerInfo.Save: every player brings their own, the host's the world map's on both), in pieces the other says it has;
// the host's start waits for both to be there
bool partyIsStory(void);
void partySetStory(bool story);                   // the host's
// The party's mode (story mode's and survival's bring each 3DS's save to the other: survival's crystals are the heroes')
int  partyMode(void);
bool partyIsSurvival(void);
void partySetMode(int mode);                      // the host's
void partySetSurvivalStart(int skipToLevel, bool intro); // the host's, before its start
void partySetStoryNew(bool storyNew);
// (a while without news from the other 3DS before it's taken as gone: both on their way to a screen with loads between)
void partyGrace(void);             // the host's: a new story (its intro and first stage first)
// The party's game over, the party not: its character select again (the map left, the game over's Select Hero), a new
// start to come; the saves sent again as they are now
void partyRestart(void);
void partySetSave(const void* save, size_t size); // this 3DS's save as it is now (copied)
bool partySavesDone(void);
const void* partyOtherSave(size_t* size);         // the other 3DS's (once done)
extern GameCoop gPartyCoop; // the same as gameRun takes it (the front end's, as it ends: the heroes' folders)

// The host's game as it goes, with a place free (the other player's left it): the party's messages answered, the beacon
// saying it can be joined. Once a frame while playing.
void partyInGame(bool joinable);
// The host's, its game about to stop a while (a stage's load, a survival dimension's): a guest waiting in its character
// select told to wait (its silence allowed till the host's next news, HOLD_MS at most)
void partyHold(void);
// The host's, its game not to be joined any more (a survival run past the waves it takes players in): a guest waiting in
// its character select sent away (PARTY_NOTE_CLOSED), its place freed
void partyTurnAway(void);
// The guest's ready (the host's game joinable; story mode, survival: both saves sent): its name and control options (its
// hero's picked in the game, CharacterSelectionPanel's game mode)
bool partyJoinWanted(PartyMember* out, PlayerControls* controls);
// The guest's: the party it joined has its game going (no character select: it waits for the host's start, its hero
// picked in the game), and whether the host's game still says it can be joined
bool partyJoinedGame(void);
bool partyHostJoinable(void);
// The guest's, in the host's character select as the host started its game alone (the party left open, CharacterSelect.
// Accept's host alone): that game's joined as it goes from here (partyJoinedGame), as if it had been going at the join
void partyJoinGoingGame(void);
// The host's game started for the guest (joining it as it goes): the stage, the lockstep's next number; said again until
// it's answered (partyJoinAnswered)
void partyStartJoin(int stage, uint32_t session, uint32_t mapVisits, uint32_t seed, bool disableShake,
                    const int hero[PARTY_MAX], const int palette[PARTY_MAX], const PlayerControls controls[PARTY_MAX]);
bool partyJoinAnswered(void);
// The guest gone (left the game, or the join given up): its place free again
void partyGuestGone(void);
// The host's, its party's story game over for the party (the other player gone from it, partyGuestGone) and the story
// going on alone: a party of one again, as a solo game's, open to the next one (WorldMap's lobby kept, as PC's); a new
// guest already in kept, told to wait out the loads
void partyAlone(void);

// The app closing: everything ended, waited for
void partyExit(void);
