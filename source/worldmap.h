// Story mode's world map (WorldMap, the HUD of the scene 2d\Level\Scene2d\WorldMap): the van drives between the
// stages' waypoints along the map's paths, the paths and waypoints a stage completed for the first time unlocks
// revealed in turn; the level overview of the stage it's at; A plays it. The side missions: revealed once their
// cameos are found, their overview, their menu (A), their reward once their collectibles are all found.
#pragma once
#include <citro2d.h>

#include "frontend.h"
#include "save.h"

enum { WORLDMAP_STAGE, WORLDMAP_LEAVE, WORLDMAP_QUIT };

// Runs the world map for the player's character (choice). justCompleted: the stage (1-16) just completed
// (GameInfo.HasJustCompletedCurrentLevel: its first completion reveals what it unlocks), 0 for none.
// WORLDMAP_STAGE: a stage picked (*stage, 1-16); WORLDMAP_LEAVE: the map left (B, confirmed: to the character
// select); WORLDMAP_QUIT: the app is closing.
int worldMapRun(C3D_RenderTarget* top, const FrontendChoice* choice, int justCompleted, int* stage);
// Story mode's co-op (NULL: none): the map runs in step on every 3DS from now on, on the host's buttons (the game's
// WorldMap: only the host drives; the save it shows the host's, worldMapUseSave). WORLDMAP_COOP_END: the co-op game's
// over (the other 3DS gone, out of step, or this one gave up: coop->ended)
// WORLDMAP_LEFT_PARTY: this 3DS's player (the other player, not the host) left the map, and the party (its own leave
// popup: B, then A); the host's map goes on alone, worldMapCoopAlone saying so afterwards.
// WORLDMAP_PARTY: one player on the map, its party's become two (the dash: this 3DS joined one, or one joined this
// 3DS's): the party's character select next.
enum { WORLDMAP_COOP_END = WORLDMAP_QUIT + 1, WORLDMAP_LEFT_PARTY, WORLDMAP_PARTY };
struct GameCoop;
void worldMapSetCoop(struct GameCoop* coop, uint32_t session, int local);
bool worldMapCoopAlone(void);
// A stage's ("StageNN") cameos and collectibles, as its StageData counts them (worldmap.txt's T line; 0: none)
int worldMapStageSecrets(const char* stage);
// SaveGame.OnSideMissionCollectiblePickUp's side mission part, in a stage (the collectible already in the save, which
// the caller writes): its type's collectibles all found, the side mission asking for them redeemable (its "ready"
// reveal on the world map next time). Uses worldMapReadPickups' table.
void worldMapCollectibleFound(SaveGame* save, const uint8_t id[16]);
// The save the map shows and changes from now on: this 3DS's own (saveGet, or NULL), or in a story co-op game the
// host's (on the other 3DS, the copy of it the party brought: changed alike, never written)
void worldMapUseSave(SaveGame* s);
// worldmap.txt's pickups and side missions read (once), for the two calls around this one to use during play
void worldMapReadPickups(void);
// BiggestFanAchievementInfo.UpdateBiggestFanAchievement (cameo) / AntiqueStoreAchievementInfo.
// UpdateAntiqueStoreAchievement: their stat raised to the number of types with one found (the map needn't be running)
void worldMapUpdatePickupStat(bool cameo);
