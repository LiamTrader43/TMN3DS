// Story mode's world map (WorldMap, the HUD of the scene 2d\Level\Scene2d\WorldMap): the van drives between the
// stages' waypoints along the map's paths, the paths and waypoints a stage completed for the first time unlocks
// revealed in turn; the level overview of the stage it's at; A plays it. The side missions: revealed once their
// cameos are found, their overview, their menu (A), their reward once their collectibles are all found.
#pragma once
#include <citro2d.h>

#include "frontend.h"

enum { WORLDMAP_STAGE, WORLDMAP_LEAVE, WORLDMAP_QUIT };

// Runs the world map for the player's character (choice). justCompleted: the stage (1-16) just completed
// (GameInfo.HasJustCompletedCurrentLevel: its first completion reveals what it unlocks), 0 for none.
// WORLDMAP_STAGE: a stage picked (*stage, 1-16); WORLDMAP_LEAVE: the map left (B, confirmed: to the character
// select); WORLDMAP_QUIT: the app is closing.
int worldMapRun(C3D_RenderTarget* top, const FrontendChoice* choice, int justCompleted, int* stage);
// A stage's ("StageNN") cameos and collectibles, as its StageData counts them (worldmap.txt's T line; 0: none)
int worldMapStageSecrets(const char* stage);
// SaveGame.OnSideMissionCollectiblePickUp's side mission part, in a stage (the collectible already in the save, which
// the caller writes): its type's collectibles all found, the side mission asking for them redeemable (its "ready"
// reveal on the world map next time). Uses worldMapReadPickups' table.
void worldMapCollectibleFound(const uint8_t id[16]);
// worldmap.txt's pickups and side missions read (once), for the two calls around this one to use during play
void worldMapReadPickups(void);
// BiggestFanAchievementInfo.UpdateBiggestFanAchievement (cameo) / AntiqueStoreAchievementInfo.
// UpdateAntiqueStoreAchievement: their stat raised to the number of types with one found (the map needn't be running)
void worldMapUpdatePickupStat(bool cameo);
