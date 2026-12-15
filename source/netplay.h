// Local wireless co-op's lockstep: every console runs the whole game, and only the players' inputs travel. A frame is
// ticked once every player's input for it is in, the same inputs on every console, so the game plays the same on each
// (its logic runs at a fixed step and reads nothing else). A console's own input goes NET_INPUT_DELAY frames ahead of
// the frame it's ticked in, the time it has to reach the others; every packet repeats the newest inputs, so a lost one's
// come with the next (the 3DS's local wireless doesn't resend). Every NET_PRINT_EVERY frames each console's fingerprint
// of the game goes along too: one that differs is a desync.
//
// No 3DS calls in here (the link is the caller's): the PC test runs it over a link that loses, delays, repeats and
// reorders packets.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MAX_PLAYERS 2  // (the port's cap: scene.h's SCENE_MAX_PLAYERS)
#define NET_INPUT_DELAY 3  // frames from a console's input to the frame it's ticked in (50 ms)
#define NET_RING        64 // inputs kept per player (a power of two)
#define NET_SEND_BACK   16 // the newest inputs a packet repeats (more than the most a console can be ahead: 2 delays + 1)
#define NET_PRINT_EVERY 60 // frames between fingerprints
#define NET_PRINT_RING  8
#define NET_MAGIC       0x504E4D54u // "TMNP": every lockstep packet's first four bytes

// A frame's input as the console read it: the buttons (hidKeysHeld, and hidKeysDown since the last input taken) and the
// circle pad's raw position (hidCircleRead). Every console turns it into the game's input the same way.
typedef struct {
	uint32_t held, down;
	int16_t  cx, cy;
} NetInput;

// The connection to the other consoles: a packet to all of them, and the next one waiting (its size; 0: none)
typedef struct {
	void*  ctx;
	void   (*send)(void* ctx, const void* data, size_t size);
	size_t (*recv)(void* ctx, void* buf, size_t size);
} NetLink;

typedef struct {
	NetLink  link;
	uint32_t session;                     // (the game's stage load: packets of another are dropped)
	int      local, players;              // this console's player, and how many there are
	uint32_t frame;                       // the next frame to tick
	uint32_t have[NET_MAX_PLAYERS];       // every player's inputs known for the frames below this
	uint32_t acked[NET_MAX_PLAYERS];      // what each other console said it has of ours
	NetInput in[NET_MAX_PLAYERS][NET_RING];
	struct { uint32_t frame, print; bool set; } prints[NET_PRINT_RING], theirs[NET_MAX_PLAYERS][NET_PRINT_RING];
	uint32_t lastPrintFrame, lastPrint;   // (ours, the newest: sent along)
	bool     printed;
	int64_t  desyncFrame;                 // the first frame whose fingerprints differed (-1: none)
	uint32_t nowMs, lastHeardMs[NET_MAX_PLAYERS];
	bool     left[NET_MAX_PLAYERS];       // a player that's left the game (netplayDrop)...
	uint32_t until[NET_MAX_PLAYERS];      // ...its frames ending below this one
	uint32_t game;                        // (the game's number: a quit's for the whole game, whichever load it was in)
	bool     quit[NET_MAX_PLAYERS];       // a console said it's leaving
	bool     quitDesync;                  // ...because the games parted (it saw the fingerprints differ first)
	uint32_t packetsIn, packetsOut, dropped; // (for the bottom screen's numbers)
} Netplay;

// A session's start (each stage's): every player's first NET_INPUT_DELAY frames are empty inputs. The game's number
// (netplaySetGame) and who's left it carry over from the session before.
void netplayStart(Netplay* np, const NetLink* link, uint32_t session, int local, int players, uint32_t nowMs);
// A new game (its own number, the same on every console: a quit from it counts in any of its sessions); everyone in it
void netplaySetGame(Netplay* np, uint32_t game);
// Whether this console's input for the next frame it hasn't got one for is wanted now (it stays NET_INPUT_DELAY ahead)
bool netplayWantsLocal(const Netplay* np);
void netplayAddLocal(Netplay* np, const NetInput* in);
// The packets waiting read, and ours sent (once a frame, after netplayAddLocal)
void netplayPump(Netplay* np, uint32_t nowMs);
// Whether every player's input for the next frame is in; then the inputs (one per player), and the frame's done
bool netplayReady(const Netplay* np);
void netplayTake(Netplay* np, NetInput out[NET_MAX_PLAYERS]);
// The game's fingerprint after ticking a frame (every NET_PRINT_EVERY frames: frame % NET_PRINT_EVERY == 0)
void netplayPrint(Netplay* np, uint32_t frame, uint32_t print);
// The longest any other console's been silent (ms)
uint32_t netplaySilentMs(const Netplay* np);
// Leaving: said a few times (the others then stop waiting for this console)
void netplaySendQuit(Netplay* np);    // (with desyncFrame set: says so)
bool netplayPeerQuit(const Netplay* np);  // (one that's still in the game: not dropped yet)
bool netplayPeerQuitDesync(const Netplay* np);
// A player out of the game: its inputs from frame `at` on (at most the ones here already) not waited for, empty ones in
// their place; for the rest of the game. -1: none of its frames from here on.
void netplayDrop(Netplay* np, int player, uint32_t at);
// A player back in the game (joining it as it goes): waited for again, from the next session's start
void netplayRejoin(Netplay* np, int player);
// Whether a player's in the game for a frame (its input's taken for it)
bool netplayIn(const Netplay* np, int player, uint32_t frame);
// The players that quit (said so) or went silent for more than ms, and are still in: a bit each
uint32_t netplayQuitters(const Netplay* np);
uint32_t netplaySilent(const Netplay* np, uint32_t ms);
// How many consoles are left in the game (this one too)
int netplayCount(const Netplay* np);
