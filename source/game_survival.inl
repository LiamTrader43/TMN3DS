// ---- Survival (GameMode.Survival: SurvivalContext, one dimension's scene at a time) ----
// (game.c's, included at its end: its loaders, its drawing and its pause menu. tools/scene_test runs the same frames
// against the real engine: what's here is what it does, plus the loading, the drawing and the menus around it.)

#define SURV_DIFFICULTY 1     // (MainMenu's Survival Start Game: DifficultySetting Normal)
#define SURV_QUIT_FADE  1.0f  // (ConfirmedReturnToMainMenu: SwitchToContext(main menu, 1 s, black))

static SurvivalInfo         gSurvInfo;
static Survival             gSurv;
static SurvivalContextRun   gSurvRun;
static const Characters*    gSurvChars;
static const AttackList*    gSurvAttacks;
// The run's players (PlayerManager's: one, or a party's), each its hero, its set, its PlayerInfo kept between its spawns
// (the pooled player in the scene: SpawnPlayer to its cleanup, gPlayersIn), its save (this 3DS's own; the other 3DS's
// player's the party's copy of it, changed alike on both)
static const TchrCharacter* gSurvChrs[SCENE_MAX_PLAYERS];
static const AnimSet*       gSurvPlayerSets[SCENE_MAX_PLAYERS];
static bool                 gSurvCarrying[SCENE_MAX_PLAYERS]; // (its PlayerInfo kept from an earlier spawn: HP, lives, score)
static PlayerCarry          gSurvCarry[SCENE_MAX_PLAYERS];
static SaveGame*            gSurvSaves[SCENE_MAX_PLAYERS];
static GameCoop*            gSurvCoop;        // (a party's run: in step)
static int                  gSurvLocal;       // (this 3DS's player)
#define gSurvChr gSurvChrs[gSurvLocal]      // (this 3DS's player's hero: its save's, its achievements')
static bool                 gSurvSeenIntro;   // GameInfo.HasSeenSurvivalIntro (the session's)
static int                  gSurvCardDimension = -1; // (the last dimension whose card was shown: the endings' picture)
static bool                 gSurvTracked[SCENE_MAX_PLAYERS]; // SurvivalInfo.SetupCrystalTracker: each hero's crystals at its first one
static Hud*                 gSurvHudOthers[SCENE_MAX_PLAYERS]; // (a party's other players' HUDs: each its panel and overlays)
static uint8_t              gSurvStartCrystals[SCENE_MAX_PLAYERS][SAVE_SURVIVAL_DIMENSIONS];
static JoinEnv              gSurvJoinEnv;     // (a player joining the run as it goes: what adds it; set at the run's start)
static bool                 gSurvClosedOut;   // (this 3DS's player was picking its hero as the run closed to joining)

bool gameSurvivalSeenIntro(void) { return gSurvSeenIntro; }

// The snapshot (a player joining the run as it goes): the run's state, registered for the run's length only (stale
// between runs, their pointers into what's gone)
static void survSnapStatics(bool on)
{
	if (on) {
		SNAP_STATIC(gSurvInfo, SurvivalInfo);
		SNAP_STATIC(gSurv, Survival);
		SNAP_STATIC(gSurvRun, SurvivalContextRun);
		SNAP_STATIC(gSurvCarrying, bool);
		SNAP_STATIC(gSurvCarry, PlayerCarry);
		SNAP_STATIC(gSurvTracked, bool);
		SNAP_STATIC(gSurvStartCrystals, uint8_t);
		SNAP_STATIC(gSurvActive, bool);
		SNAP_STATIC(gPlayerCanVote, bool);
	} else {
		void* const all[] = { &gSurvInfo, &gSurv, &gSurvRun, gSurvCarrying, gSurvCarry, gSurvTracked, gSurvStartCrystals,
		                      &gSurvActive, gPlayerCanVote };
		for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++)
			snapStaticForget(all[i]);
	}
}
static float                gSurvForegroundAlpha = 1; // (SetForegroundAlpha's, as the stage draws it; gSurvActive:
                                                       // a survival dimension is what's drawn, gSurvStage its stage)

// A player set up (playerInit: added to the scene's lists, which the caller takes it out of if it isn't spawning): its
// hero, PlayerID, control options and class
static void survInitPlayer(Scene* s, int id)
{
	Player* p = &gPlayers[id];
	playerInit(p, gSurvChrs[id], &gSurvChars->hdr->settings, gSurvPlayerSets[id], gSurvAttacks, s, NULL, NULL);
	p->playerId = id;
	p->controls = gSurvCoop ? &gSurvCoop->controls[id] : NULL;
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, gSurvChrs[id]->name);
	if (cls)
		playerSetClass(p, cls);
}

// Scene2d.SpawnPlayer: the hero's pooled player (POOLED_<character>_000), set up as the harness does: Init each time,
// its class, at the run's first spawn the survival power level's bonuses (its player's save's hero's crystals), after
// that the player info it had (its pushback factor as it is: the same pooled object, no Init of it on a respawn). Not
// one out of lives (GamePlayerInfo.CanCurrentlySpawn: a co-op player's, till the crystal meter's revive)
static bool survSpawnPlayer(Scene* s, int id, Vec3 pos, bool forced, void* ctx)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerCount || gPlayersIn[id] || !gInSession[id] || picking(id))
		return false;
	if (gSurvCarrying[id] && gSurvCarry[id].lifeCount <= 0)
		return false;
	Player* p = &gPlayers[id];
	if (gSurvCarrying[id] && gSurvCarry[id].keepsPushback)
		gSurvCarry[id].pushbackSpeedFactor = p->c.pbSpeedFactor;
	survInitPlayer(s, id);
	if (!gSurvCarrying[id])
		playerSetSurvivalStats(p, gSurv.data, saveHeroCrystalTotal(gSurvSaves[id], gSurvChrs[id]->name), gSurvInfo.kidsMode);
	else
		playerApplyCarry(p, &gSurvCarry[id]);
	playerLinkMessages(p);
	playerSpawn(p, pos.x, pos.y, pos.z, forced);
	p->c.obj.pooled = true;
	gPlayersIn[id] = true;
	return true;
}

// GamePlayerInfo.Lives and HP of a player out of the scene (SurvivalHost: as it left it, or before its first spawn its
// starting lives), and setting them (the crystal meter's revive)
static bool survPlayerInfo(void* ctx, int id, int* lives, int* hp)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerCount)
		return false;
	if (gPlayersIn[id]) {
		*lives = gPlayers[id].lifeCount;
		*hp = gPlayers[id].c.hp;
	} else if (gSurvCarrying[id]) {
		*lives = gSurvCarry[id].lifeCount;
		*hp = gSurvCarry[id].hp;
	} else {
		*lives = gSurv.data ? gSurv.data->startingLifeCount : 1;
		*hp = 1;
	}
	return true;
}

static void survSetPlayerInfo(void* ctx, int id, int lives, int hp)
{
	(void)ctx;
	if (id < 0 || id >= gPlayerCount)
		return;
	if (gPlayersIn[id]) {
		gPlayers[id].lifeCount = lives;
		playerSetHP(&gPlayers[id], hp);
	} else if (gSurvCarrying[id]) {
		gSurvCarry[id].lifeCount = lives;
		gSurvCarry[id].hp = hp;
	}
}

// A player out of the scene (the arena's cleanup took its pooled object back, or another dimension's next): its
// PlayerInfo kept for its next spawn
static void survKeepPlayer(int id, bool samePooledObject)
{
	if (!gPlayersIn[id])
		return;
	gSurvCarry[id] = playerSaveCarry(&gPlayers[id]);
	gSurvCarry[id].keepsPushback = samePooledObject; // (the same pooled object: no Init on its next spawn)
	gSurvCarrying[id] = true;
	gPlayersIn[id] = false;
}

static void survHudTick(Scene* s, float dt, void* ctx) { (void)s; survivalHudTick(ctx, dt); }

// A player joining the run as it goes, its hero picked (joinAddPlayer's, survival's), the same on both 3DSes: its hero,
// set, save (the other 3DS's copy of it here), out of the scene till the spawner brings it in, its survival stats from
// its save's crystals, its HUD panel waiting for that
static void survJoinAddPlayer(const JoinEnv* e, Scene* scene, int k, int character, int palette, const PlayerControls* controls)
{
	GameCoop* coop = gCoop;
	u64 t0 = svcGetSystemTick();
	gDataReadHook = joinMusicFeed; // (the music's stream fed between the load's files)
	const TchrCharacter* kc = &e->chars->chars[character];
	joinFreeOldCharacter(k, kc);
	e->characters[k] = character;
	gSurvChrs[k] = kc;
	gPlayerPalettes[k] = palette > 0 ? palette : DEFAULT_PALETTE;
	coop->controls[k] = *controls;
	joinSetCoopCharacter(coop, k, kc->animSet, palette);
	joinOwnHeroPicked(k);
	gSurvSaves[k] = coop->saves[k] ? coop->saves[k] : saveGet();
	gSurvCarrying[k] = gSurvTracked[k] = gPlayersIn[k] = false;
	if (k == 1)
		gSecondPlayerSet = kc->animSet;
	joinMusicFeed();
	joinLoadCharacterBank(kc->animSet);
	gSurvPlayerSets[k] = dataSet(kc->animSet);
	if (!strcmp(kc->name, "Casey") && k == coop->local) // (Player.LoadPlayerInfo: this 3DS's player's)
		achievementUnlock(ACH_BEWARE_LAWBREAKERS);
	survInitPlayer(scene, k);
	sceneUnaddPlayer(scene, &gPlayers[k]);
	scene->objectCount--;
	if (!scene->started)
		scene->levelCount--;
	playerSetSurvivalStats(&gPlayers[k], gSurv.data, saveHeroCrystalTotal(gSurvSaves[k], kc->name), gSurvInfo.kidsMode);
	gInSession[k] = true;
	coop->picking &= ~(1u << k);
	setSessionPlayers(scene);
	preloadPlayer(&gLevel, scene, &gPlayers[k], gSurvPlayerSets[k], true);
	Hud* h = k ? e->hudOthers[k] : e->hud;
	hudPanelRejoin(h);
	if (k && h)
		hudPanelStart(h, &gPlayers[k]);
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, kc->name);
	int hero = frontendHeroOfAnimSet(kc->animSet);
	hudPanelPick(h, hero >= 0 ? frontendHeroInternalName(hero) : kc->name, cls ? cls->p.infoShortName : kc->name,
	             gPlayerPalettes[k], false, true);
	gDataReadHook = NULL;
	joinMusicFeed();
	playlogNote("join: player %d picked %s (palette %d), survival wave %d, set up in %.0f ms", k + 1, kc->name, palette,
	            gSurvInfo.waveCount, (svcGetSystemTick() - t0) / (float)CPU_TICKS_PER_MSEC);
}

// (a player picking its hero: no character yet, the run's loads as for P1's hero (nothing more loaded); its save the other
// 3DS's copy here; nothing kept from the player whose place it took)
static void survSetPicking(int k, bool on)
{
	GameCoop* coop = gCoop;
	if (!on || !coop)
		return;
	gSurvChrs[k] = gSurvChrs[0];
	gSurvPlayerSets[k] = gSurvPlayerSets[0];
	gSurvSaves[k] = coop->saves[k] ? coop->saves[k] : saveGet();
	gSurvCarrying[k] = gSurvTracked[k] = false;
}

// SurvivalInfo.IsLocked: the run past the waves it takes players in (kids mode: never)
static bool survClosed(void)
{
	return !(gSurvInfo.kidsMode || !gSurv.data || gSurvInfo.waveCount <= gSurv.data->waveCountLock);
}

// Whether the run can take a joining player now: a wave being fought (or about to be), nothing between (a portal's vote,
// a dimension's change, the game over, a fade)
static bool survJoinSafe(float quitFade)
{
	return gSurvActive && quitFade < 0 && (gSurv.state == SURV_ARENA || gSurv.state == SURV_PRE_ARENA) &&
	       gSurvRun.loadingState == SURV_CONTEXT_NONE && !gSurv.hud.collapseActive && gContextSkips == 0;
}
static void survSwitch(void* ctx, int where, float duration) { (void)ctx; survivalContextSwitch(&gSurvRun, where, duration); }
static void survPlayMusic(void* ctx, const char* music, const char* intro)
{
	(void)ctx;
	audioPlayMusic(music, intro, true, false, 1);
}
// GameInfo.OnGameOver's ApplyArenaEndSurvivalStats (the session's time is counted as it goes: SurvivalContext.Tick)
static void survOnGameOver(void* ctx) { (void)ctx; }

// GamePlayerInfo.AddSurvivalCrystals (its player's hero's, in its save: this 3DS's own written, a save requested; the
// other 3DS's player's copy changed alike), its CrystalTracker set up first
static void survCrystalHook(int id, int dimension)
{
	if (id < 0 || id >= gPlayerCount)
		return;
	uint8_t* c = saveHeroCrystals(gSurvSaves[id], gSurvChrs[id]->name);
	if (!c || dimension < 0 || dimension >= SAVE_SURVIVAL_DIMENSIONS)
		return;
	if (!gSurvTracked[id]) {
		memcpy(gSurvStartCrystals[id], c, sizeof(gSurvStartCrystals[id]));
		gSurvTracked[id] = true;
	}
	c[dimension] = c[dimension] < 255 ? (uint8_t)(c[dimension] + 1) : 255;
	if (gSurvSaves[id] != saveGet())
		return;
#ifdef SURVIVAL_TEST
	u64 t0 = svcGetSystemTick();
#endif
	saveWriteLater();
#ifdef SURVIVAL_TEST
	playlogNote("crystal hook: save requested in %.2f ms", (svcGetSystemTick() - t0) / (float)CPU_TICKS_PER_MSEC);
#endif
}

// SaveGame.HighestSurvivalLevel = Max(it, level), a save requested (TravelDeeper's)
static void survSaveHighestLevel(int level)
{
	SaveGame* s = saveGet();
	if (level > s->highestSurvivalLevel) {
		s->highestSurvivalLevel = level;
		saveWriteLater();
	}
}

// SurvivalManager.SetForegroundAlpha's decorations: the stage's sprites and anims on AboveForeground and the layers in
// front of it, drawn at the manager's foreground alpha (a level object's own fade keeps its own)
static void survLinkForeground(Stage* st)
{
	int fg = -1;
	for (int p = 0; p < (int)st->hdr->priorityCount && fg < 0; p++)
		if (!strcmp(stageString(st, st->priorities[p].name), "AboveForeground"))
			fg = p;
	if (fg < 0)
		return;
	for (uint32_t i = 0; i < st->hdr->spriteCount; i++)
		if (st->sprites[i].priority >= fg && !st->spriteAlpha[i])
			st->spriteAlpha[i] = &gSurvForegroundAlpha;
	for (uint32_t i = 0; i < st->hdr->animCount; i++)
		if (st->anims[i].priority >= fg && !st->animAlpha[i])
			st->animAlpha[i] = &gSurvForegroundAlpha;
}

// Whether a level BasicAnim's layer is a foreground one (the manager's alpha on it too)
static bool survForegroundLayer(const Stage* st, const char* layer)
{
	if (!layer)
		return false;
	int fg = -1, at = -1;
	for (int p = 0; p < (int)st->hdr->priorityCount; p++) {
		const char* n = stageString(st, st->priorities[p].name);
		if (!strcmp(n, "AboveForeground"))
			fg = p;
		if (!strcmp(n, layer))
			at = p;
	}
	return fg >= 0 && at >= fg;
}

// The dimension's name in lower case (its stage's file name)
static void survLower(const char* name, char* out, size_t size)
{
	snprintf(out, size, "%s", name);
	for (char* q = out; *q; q++)
		*q = (char)tolower((unsigned char)*q);
}

// A set's sheets let go of (its own view's: the views of its other rows share them; drawn again, they load again)
static void survDropSheets(const AnimSet* data)
{
	for (int i = 0; data && i < gSheetSetCount; i++) {
		AnimSet* v = &gSheetSets[i].view;
		if (gSheetKeys[i].data != data || !gSheetSets[i].ok || v->sharesSheets || !v->sheetState)
			continue;
		for (int k = 0; k < v->hdr->sheetCount; k++)
			if (v->sheetState[k] == 1) {
				C3D_TexDelete(&((C3D_Tex*)v->sheets)[k]);
				memset(&((C3D_Tex*)v->sheets)[k], 0, sizeof(C3D_Tex));
				v->sheetState[k] = 0;
			}
	}
}

// The backgrounds' pictures (their TextureGameObjects: drawn by the stage, not scene objects here): only the arena's
// background group's are in the scene (StartWave: the groups' members out, the wave's and the background's back in)
static void survShowBackgroundSprites(const Stage* st)
{
	const Survival* sm = &gSurv;
	const LvlObject* objs = (const LvlObject*)((const uint8_t*)gLevel.blob + gLevel.lh->objectsOffset);
	for (int pass = 0; pass < 2; pass++) // (every group's off, then the active one's on)
		for (int g = 0; g < sm->groups->groupCount; g++) {
			if (pass == 1 && g != sm->activeBackgroundGroup)
				continue;
			const LvlGroup* gr = &sm->groups->groups[g];
			for (int k = 0; k < gr->memberCount; k++) {
				int idx = sm->groups->members[gr->firstMember + k];
				if (idx < 0 || (uint32_t)idx >= gLevel.lh->objectCount || objs[idx].kind != LVL_OBJ_OTHER ||
				    objs[idx].data < 0 || (uint32_t)objs[idx].data >= st->hdr->spriteCount)
					continue;
				st->spriteOff[objs[idx].data] = pass == 0;
			}
		}
}

// The arena's sheets (SurvivalManager.StartWave's end, behind the black): the wave's enemies (their equipment) and the
// background group's pieces loaded; the other waves' enemies and backgrounds let go of (a set this arena uses kept).
// The dimension's pools' enemies stay loaded (levelLoad's preload).
#define SURV_ARENA_SETS 96
#define SURV_LISTED_SETS 128 // (survArenaStarted's lists of different sets)

static bool survSetListed(const AnimSet* const* list, int count, const AnimSet* set)
{
	for (int i = 0; i < count; i++)
		if (list[i] == set)
			return true;
	return false;
}

// (set put on the list if it isn't on it: false if there's no room left for it)
static bool survListSet(const AnimSet** list, int* count, const AnimSet* set)
{
	if (!set || survSetListed(list, *count, set))
		return true;
	if (*count >= SURV_LISTED_SETS)
		return false;
	list[(*count)++] = set;
	return true;
}

static void survArenaStarted(void* ctx)
{
	(void)ctx;
	const Survival* sm = &gSurv;
	const LvlHeader* lh = gLevel.lh;
	if (gSurvActive && gSurvStage) // (a dimension's first arena: survLoadDimension, once its stage is linked)
		survShowBackgroundSprites(gSurvStage);
	const LvlObject* objs = (const LvlObject*)((const uint8_t*)gLevel.blob + lh->objectsOffset);
	struct { const AnimSet* set; int row, basic; } need[SURV_ARENA_SETS]; // (basic: a background piece's BasicAnim)
	int n = 0;
	// (the wave's members: the dimension's objects marked active)
	for (int d = 0; d < sm->dimensionObjectCount && n < SURV_ARENA_SETS - 1; d++) {
		const SceneObject* o = sm->dimensionObjects[d];
		if (!sm->activeMember[d] || !o || o->kind != OBJ_ENEMY)
			continue;
		const Enemy* e = (const Enemy*)o;
		need[n].set = e->c.anim.set;
		need[n].basic = -1;
		need[n++].row = e->data->e.shaderPaletteIndex;
		if (e->c.hasEquip && e->c.equip.set) {
			need[n].set = e->c.equip.set;
			need[n].basic = -1;
			need[n++].row = OBJECT_PALETTE;
		}
	}
	// (the background group's pieces)
	int g = sm->activeBackgroundGroup;
	if (g >= 0 && sm->groups && (uint32_t)g < lh->groupCount) {
		const LvlGroup* gr = &sm->groups->groups[g];
		for (int k = 0; k < gr->memberCount && n < SURV_ARENA_SETS; k++) {
			int idx = sm->groups->members[gr->firstMember + k];
			if (idx < 0 || (uint32_t)idx >= lh->objectCount || objs[idx].kind != LVL_OBJ_BASICANIM)
				continue;
			uint32_t b = (uint32_t)objs[idx].data;
			if (b < lh->basicAnimCount && gLevel.basicLayers[b] && gLevel.basicAnims[b].anim.set) {
				need[n].set = gLevel.basicAnims[b].anim.set;
				need[n].basic = (int)b;
				need[n++].row = gLevel.basicRows[b];
			}
		}
	}
	// The other waves' enemies and the other backgrounds: their sheets let go of
	bool* pooled = calloc(lh->enemyCount ? lh->enemyCount : 1, 1);
	const LvlPool* pools = (const LvlPool*)((const uint8_t*)gLevel.blob + lh->poolsOffset);
	for (uint32_t p = 0; pooled && p < lh->poolCount; p++)
		for (int j = 0; j < pools[p].count; j++)
			if (objs[pools[p].firstObject + j].kind == LVL_OBJ_ENEMY && (uint32_t)objs[pools[p].firstObject + j].data < lh->enemyCount)
				pooled[objs[pools[p].firstObject + j].data] = true;
	// (the sets kept noted once: this arena's, and those of the pools' enemies (anim or equipment); then each other
	// enemy's set looked at once, in the order the enemies first use them, as dropping a set again does nothing more.
	// Past the lists' room: every set looked at the long way)
	const AnimSet* kept[SURV_LISTED_SETS];
	const AnimSet* seen[SURV_LISTED_SETS];
	int keptCount = 0, seenCount = 0;
	bool keptAll = true;
	for (int j = 0; j < n; j++)
		keptAll &= survListSet(kept, &keptCount, need[j].set);
	for (uint32_t q = 0; pooled && q < lh->enemyCount; q++)
		if (pooled[q]) {
			const Character* c = &gLevel.enemies[q].c;
			keptAll &= survListSet(kept, &keptCount, c->anim.set);
			if (c->hasEquip)
				keptAll &= survListSet(kept, &keptCount, c->equip.set);
		}
	for (uint32_t i = 0; pooled && i < lh->enemyCount; i++) {
		const Character* c = &gLevel.enemies[i].c;
		if (pooled[i])
			continue;
		const AnimSet* sets[2] = { c->anim.set, c->hasEquip ? c->equip.set : NULL };
		for (int k = 0; k < 2; k++) {
			if (!sets[k] || survSetListed(seen, seenCount, sets[k]))
				continue;
			survListSet(seen, &seenCount, sets[k]);
			bool needed = keptAll && survSetListed(kept, keptCount, sets[k]);
			for (int j = 0; !keptAll && j < n && !needed; j++)
				needed = need[j].set == sets[k];
			// (a pool's enemy or a pooled object using the same set: kept)
			for (uint32_t q = 0; !keptAll && !needed && q < lh->enemyCount; q++)
				needed = pooled[q] && (gLevel.enemies[q].c.anim.set == sets[k] ||
				                       (gLevel.enemies[q].c.hasEquip && gLevel.enemies[q].c.equip.set == sets[k]));
			if (!needed)
				survDropSheets(sets[k]);
		}
	}
	seenCount = 0; // (each background's set looked at once too)
	for (uint32_t b = 0; b < lh->basicAnimCount; b++) {
		const BasicAnim* ba = &gLevel.basicAnims[b];
		if (!ba->data || !ba->data->isSurvivalBackground || !ba->anim.set || survSetListed(seen, seenCount, ba->anim.set))
			continue;
		survListSet(seen, &seenCount, ba->anim.set);
		bool needed = false;
		for (int j = 0; j < n && !needed; j++)
			needed = need[j].set == ba->anim.set;
		if (!needed)
			survDropSheets(ba->anim.set);
	}
	// (the loads from here decoded beside the reading: data.c)
	dataDecodeBegin();
	// The boss transformations (drawn as the player while it has one: PlayerMutation.Render): the player's, or the one it
	// spawns in with, loaded now whole; the others let go of
	{
		int want = gPlayer.mutationLoaded && playerIsMutationApplied(&gPlayer) ? gPlayer.mutation.index : -1;
		if (gSurvInfo.pendingMutationIndex != 255 && gSurvInfo.pendingMutationIndex >= 0)
			want = gSurvInfo.pendingMutationIndex;
		const LvlSurvival* sv = gSurv.data;
		for (int i = 0; sv && i < sv->mutationCount && i < 3; i++) {
			const AnimSet* ms = sv->mutations[i].animSet[0] ? dataSet(sv->mutations[i].animSet) : NULL;
			bool bebop = !strcmp(sv->mutations[i].internalName, "Bebop");
			const AnimSet* fx = bebop && sv->bebopMutationBlastFXSet[0] ? dataSet(sv->bebopMutationBlastFXSet) : NULL;
			bool needed = false;
			for (int j = 0; j < n && !needed; j++) // (an arena's enemy of that set: kept, loaded anyway)
				needed = need[j].set == ms;
			// (the level's other users of the set: kept as the level's preload left them. Shredder's is also the
			// Paradox dimension's cutscene Shredder, whose knockout plays at the final boss's defeat)
			for (uint32_t b = 0; b < lh->basicAnimCount && !needed; b++)
				needed = gLevel.basicAnims[b].data && !gLevel.basicAnims[b].data->isSurvivalBackground &&
				         gLevel.basicAnims[b].anim.set == ms;
			for (uint32_t q = 0; q < lh->enemyCount && !needed; q++)
				needed = pooled && pooled[q] && gLevel.enemies[q].c.anim.set == ms;
			if (i == want) {
				if (ms)
					preloadAllSheets(ms, OBJECT_PALETTE);
				if (fx)
					preloadAllSheets(fx, OBJECT_PALETTE);
			} else if (!needed) {
				survDropSheets(ms);
			}
		}
	}
	free(pooled);
	// This arena's: loaded now (the background's pieces as they play; the enemies' whole)
	for (int j = 0; j < n; j++) {
		if (need[j].basic < 0) {
			preloadSheets(need[j].set, need[j].row, NULL, 0);
			continue;
		}
		// (a background piece: the animations it plays, BasicSurvivalBackgroundObject's victory and defeat too)
		const BasicAnim* ba = &gLevel.basicAnims[need[j].basic];
		preloadBasicAnim(&gLevel, (uint32_t)need[j].basic);
		const char* ends[2] = { ba->data->victoryAnimation, ba->data->defeatAnimation };
		for (int k = 0; k < 2; k++)
			if (ends[k][0])
				preloadSheets(need[j].set, need[j].row, &ends[k], 1);
	}
	dataDecodeEnd();
	playlogNote("arena: wave %d, background group %d, %d sets; graphics memory free %.1f MB", sm->currentWave, g, n,
	            linearSpaceFree() / 1048576.0f);
#ifdef SURVIVAL_TEST
	playlogFlush(); // (the self-running test: the log on the SD each arena, to follow the run)
#endif
}

// The effects survival's own code spawns from the level's pools (levelLoad's preload is the level's objects' and their
// attacks'), so none loads mid-play: the mutation's morph (its "Mutation" animation, played on it), the crystal meter's
// spin trail, the strong winds' and the game over lightmote's trail (particles); the missile attacks modifier's missiles
// and their impact's debris
static void survPreloadEffects(Scene* s, const LvlSurvival* sv)
{
	preloadAttackProjectile(&gLevel, s, attackAt(s->attacks, sv->missileAttack));
	// (the boss transformations' sets read now: a mutation's is otherwise read as the player spawns in with it, a hitch
	// mid-arena)
	for (int i = 0; i < sv->mutationCount && i < 3; i++)
		if (sv->mutations[i].animSet[0])
			dataSet(sv->mutations[i].animSet);
	if (sv->bebopMutationBlastFXSet[0])
		dataSet(sv->bebopMutationBlastFXSet);
	// (the ranks' armor overlays, Enemy.SetRank's: small sets, every one the dimension's enemies can wear, loaded now in
	// their rows)
	for (uint32_t i = 0; i < gLevel.lh->enemyCount; i++) {
		const LvlEnemyFields* f = &gLevel.enemies[i].data->e;
		if (f->rank2OverlayAnimSet[0])
			preloadAllSheets(dataSet(f->rank2OverlayAnimSet), f->rank2OverlayShaderPaletteIndex);
		if (f->rank3OverlayAnimSet[0])
			preloadAllSheets(dataSet(f->rank3OverlayAnimSet), f->rank3OverlayShaderPaletteIndex);
	}
	static const char* const morph[] = { "Mutation" };
	// (and the Paradox dimension's crystal debris, its pool's particles: the final boss's crystals breaking)
	int debris = -1;
	for (int p = 0; p < s->poolCount && debris < 0; p++)
		if (s->pools[p].key && !strcasecmp(s->pools[p].key, "FX\\DebrisCrystal"))
			debris = p;
	const int pools[] = { sv->mutationMorphFXPool, sv->crystalSpinTrailPool, sv->strongWindsFXPool,
	                      sv->strongWindsIntroFXPool, sv->lightmoteTrailPool, debris };
	for (unsigned k = 0; k < sizeof(pools) / sizeof(pools[0]); k++) {
		int pool = pools[k];
		if (pool < 0 || pool >= s->poolCount || s->pools[pool].count == 0)
			continue;
		const SceneObject* o = s->pools[pool].objects[0];
		if (o->kind == OBJ_FX && k == 0) {
			preloadSheets(((const FX*)o)->anim.set, FX_PALETTE, morph, 1);
		} else if (o->kind == OBJ_FX) {
			preloadFXObjectStart((const FX*)o);
		} else if (o->kind == OBJ_PARTICLEFX) {
			const ParticleFX* pfx = (const ParticleFX*)o;
			for (int i = 0; i < pfx->systemCount; i++) {
				const LvlParticleProject* pr = pfx->systems[i].project;
				for (int q = 0; pr && q < pr->particlePatternCount; q++)
					preloadPatternSheets(&gLevel, pr->firstParticlePattern + q);
			}
		}
	}
}

// The current dimension's level and stage loaded (the last one's already gone), SurvivalContext.Init and Reset,
// ContextManager.DoneLoading. False (*failed: what) if it couldn't.
static bool survLoadDimension(Hud* hud, bool first, const char** failed)
{
	const LvlSurvivalDimension* d = &gSurvInfo.dims[gSurvInfo.currentDimension];
	char levelPath[64], stagePath[96], lower[16];
	survLower(d->name, lower, sizeof(lower));
	snprintf(levelPath, sizeof(levelPath), "level/Survival_%s.lvl", d->name);
	snprintf(stagePath, sizeof(stagePath), "stage/Survival/Dimension_%s_BasePacked.stg", lower);
	// (the next level's file first: the sets it names kept as the others go)
	setLevelCopies(levelPath);
	void* blob = readLevel(levelPath, NULL);
	freeSets(blob, blob ? gReadLevelSize : 0, gSurvChrs[0]->animSet); // (P1's kept; a party's P2's read again, as a stage's)
	if (!blob) {
		*failed = "level/Survival_<dimension>.lvl";
		return false;
	}
	const LvlHeader* lh = blob;
	const LvlSurvival* sv = lh->survivalOffset ? (const LvlSurvival*)((const uint8_t*)blob + lh->survivalOffset) : NULL;
	if (!sv) {
		linearFree(blob);
		*failed = "the dimension's survival data";
		return false;
	}
	// (each player's set: P1's kept from the last dimension's, a party's P2's read again)
	for (int k = 0; k < gPlayerCount; k++)
		if (!(gSurvPlayerSets[k] = dataSet(gSurvChrs[k]->animSet))) {
			linearFree(blob);
			*failed = gSurvChrs[k]->animSet;
			return false;
		}
	// The sounds first (a bank is one big block), every sound's state fresh
	audioResetAll();
	loadLevelBanks(levelPath, gSurvChrs[0]->animSet); // (gSecondPlayerSet: a party's P2's too)
	Stage* st = &gStages[0];
	Scene* scene = &gScenes[0];
	StageCamera* cam = &gCams[0];
	if (!stageLoad(st, stagePath)) {
		linearFree(blob);
		*failed = "stage/Survival/Dimension_<dimension>_BasePacked.stg";
		return false;
	}
	gMaps[0] = stageCollisionMap(st);
	const TstgObject* stored = stageFindObject(st, "BeatEmUpCamera");
	cameraInit(cam, st->path, st->hdr->pathCount, (float)(st->hdr->hmWidth * st->hdr->hmTileSize),
	           (float)(st->hdr->hmHeight * st->hdr->hmTileSize), stored ? stored->x : 0, stored ? stored->y : 0);
	sceneInit(scene, cam, &gMaps[0], gSurvAttacks);
	scene->difficulty = SURV_DIFFICULTY;
	scene->story = false;
	scene->growPool = growPool;
	scene->growPoolCtx = &gLevel;
	scene->spawnPlayer = survSpawnPlayer;
	scene->disableCameraShake = gDisableCameraShake;
	setSessionPlayers(scene); // (PlayerManager's players, in the scene yet or not; one that's left the game not among them)
	scene->localPlayerId = gSurvLocal; // (this 3DS's player: its save's stats and achievements)
	gRoomsLoaded = 1;
	AudioRandom r = { audioRandInt, audioRandFloat, scene };
	audioSetRandom(&r);
	// GameMode Survival through the scene's setup: the dimension's manager there (LoadDimension's scene)
	memset(&gSurv, 0, sizeof(gSurv));
	gSurv.s = scene;
	gSurv.info = &gSurvInfo;
	gSurv.data = sv;
	gSurvival = &gSurv;
	gMutationSetLoader = dataSet;
	gEnemyRankOverlayLoader = dataSet; // (Enemy.SetRank's armor overlays)
	for (int k = 0; k < gPlayerCount; k++)
		gPlayersIn[k] = false;
	enemyResetWanderSpots();
	if (!levelLoad(&gLevel, blob, true, gScenes, gSurvAttacks, failed)) {
		if (gLevel.blob != blob)
			linearFree(blob);
		gSurvival = NULL;
		return false;
	}
	stageRoomsReset(&gStageRooms);
	contextFadeReset();
	// SurvivalContext.Init (the manager: LoadDimension's rest), Reset; ContextManager.DoneLoading
	SurvivalHost host = { .ctx = NULL, .switchContext = survSwitch, .playMusic = survPlayMusic,
	                      .onGameOver = survOnGameOver, .arenaStarted = survArenaStarted,
	                      .playerInfo = survPlayerInfo, .setPlayerInfo = survSetPlayerInfo };
	survivalInit(&gSurv, &gSurvInfo, scene, sv, &gLevel.groups, &host);
	gSurv.hud.reviveSet = dataSet("anim/FX/Revive/Revive.anm");
	survivalReset(&gSurv);
	scene->hudTick = survHudTick;
	scene->hudTickCtx = &gSurv;
	contextFadeOut(0, (const uint8_t[4]){ 0, 0, 0, 255 });
	gContextFade.requestFadeOut = false;
	frontendFinishSwitch(); // (the character select's switch to it: its last update's audio tick, after the load)
	survivalContextDoneLoading(&gSurvRun);
	// The drawing: the stage's pieces with their objects, the foreground's fade, the portals' icons, the player's
	// sheets (it isn't in until it's spawned), its HUD's
	linkStageAnims(&gLevel, st, 0);
	for (uint32_t b = 0; b < gLevel.lh->basicAnimCount; b++) // (the backgrounds' with their arena: survArenaStarted)
		if (gLevel.basicLayers[b] && gLevel.basicAnims[b].data && !gLevel.basicAnims[b].data->isSurvivalBackground)
			preloadBasicAnim(&gLevel, b);
	survLinkForeground(st);
	survShowBackgroundSprites(st);
	gSurvStage = st;
	const AnimSet* icons[SURV_ICONS_COUNT] = {
		dataSet("anim/HUD/SurvivalRewards/Crystal/Crystal.anm"), dataSet("anim/HUD/SurvivalRewards/Pizza/Pizza.anm"),
		dataSet("anim/HUD/SurvivalRewards/Perk/Perk.anm"),
		dataSet("anim/HUD/SurvivalRewards/Transformation/Transformation.anm"),
		dataSet("anim/HUD/SurvivalRewards/Extract/Extract.anm") };
	for (int i = 0; i < SURV_ICONS_COUNT; i++)
		if (icons[i])
			preloadAllSheets(icons[i], OBJECT_PALETTE);
	survivalPortalSetIconSets(icons);
	survPreloadEffects(scene, sv);
	// (the portals in each tier's palette: SetTier's rows)
	for (uint32_t i = 0; i < gLevel.lh->survivalPortalCount; i++)
		for (int row = 0; row < 4 && gLevel.survivalPortals[i].anim.set; row++)
			preloadAllSheets(gLevel.survivalPortals[i].anim.set, row);
	for (int k = 0; k < gPlayerCount; k++) {
		if (first) { // (each player set up once, out of the scene: its HUD panel reads it until it's spawned)
			survInitPlayer(scene, k);
			sceneUnaddPlayer(scene, &gPlayers[k]);
			scene->objectCount--;
			if (!scene->started)
				scene->levelCount--;
			playerSetSurvivalStats(&gPlayers[k], sv, saveHeroCrystalTotal(gSurvSaves[k], gSurvChrs[k]->name), gSurvInfo.kidsMode);
		}
		// (its class from this level: the HUD's panel reads the hero's profile (name, panel set) through it before it's
		// spawned; playerInit's is an empty default, and a carried player's points into the last dimension's level, freed)
		const LvlPlayerClass* cls = levelPlayerClass(&gLevel, gSurvChrs[k]->name);
		if (cls)
			playerSetClass(&gPlayers[k], cls);
		preloadPlayer(&gLevel, scene, &gPlayers[k], gSurvPlayerSets[k], gPlayerCount > 1);
	}
	setSessionPlayers(scene); // (their characters too, now their classes are set)
	stageLoadAnimSets(st);
	hudStart(hud, scene, &gPlayer); // (each dimension's scene its own MainHUD: P1's panel; a party's others their own)
	for (int k = 1; k < gPlayerCount; k++)
		if (gSurvHudOthers[k])
			hudPanelStart(gSurvHudOthers[k], &gPlayers[k]);
	for (int k = 0; k < gPlayerCount; k++) // (a player that's left the game: no panel)
		if (!gInSession[k])
			hudPanelLeave(k ? gSurvHudOthers[k] : hud);
	for (int k = 1; k < gPlayerCount; k++) // (one still picking its hero: its panel picking)
		if (gInSession[k] && picking(k) && gSurvJoinEnv.chars)
			joinPickResume(&gSurvJoinEnv, scene, k);
	hudSurvivalStart(hud, &gSurv);
	gSurvActive = true;
	return true;
}

// GameContextManager.SwitchToContext to a SurvivalContext: the dimension's title card (its SurvivalDimension<name>
// picture and crystal, "Travelling to...", "Dimension:" and its name). Its pictures are loaded before the dimension's
// (and go with it), its bottom screen picture held back meanwhile. NULL if the data hasn't it.
static TitleCard* survCardMake(C3D_RenderTarget* top, const char* dimension)
{
	if (!top)
		return NULL;
	dataUseVideoMemory(false); // (the card's pictures go when it does)
	TitleCard* tc = titleCardCreateSurvival(dimension, fontNamed);
	dataUseVideoMemory(true); // (the dimension's, from here on)
	titleCardShowOnBottom(tc); // (its grey picture on the bottom screen for the dimension)
	return tc;
}

// The dimension loaded, its card played as a stage's is (titleCardIn): faded in from the black over 0.5 s, the title
// card jingle once it's in, the card kept up for the song's 6 seconds. (The game's survival card has no song timer and
// no voice line: it shows while the dimension loads and goes as soon as that's done. Here the loading comes first,
// behind the black and the bottom screen's "Loading...", as for the stages.) ticked: the switch's last update (the
// load's, the card's first tick) drawn already, black, by the context before.
static void survCardIn(C3D_RenderTarget* top, TitleCard* tc, bool ticked)
{
	if (!tc)
		return;
	float fade = TITLE_CARD_FADE, song = TITLE_CARD_SONG;
	bool fadedIn = false, playedJingle = false;
	if (ticked) {
		fade -= FRAME_TIME;
		titleCardTick(tc, FRAME_TIME);
	}
	while (aptMainLoop()) {
		hidScanInput();
#ifdef SURVIVAL_TEST
		testScreen("titlecard");
#endif
		if (!fadedIn) {
			fade -= FRAME_TIME;
			if (fade <= 0)
				fadedIn = true;
		}
		titleCardTick(tc, FRAME_TIME);
		if (fadedIn) {
			if (!playedJingle) {
				playedJingle = true;
				audioPlayMusic("MISC_Title_Card", "", false, false, 1);
			}
			if (song > 0)
				song -= FRAME_TIME;
		}
		audioTick(FRAME_TIME);
		titleCardBottomFade(fadedIn ? 1 : 1 - fade / TITLE_CARD_FADE); // (the bottom screen's picture with it)
		drawTitleCardFrame(top, tc, fadedIn ? 0 : fade / TITLE_CARD_FADE);
		if (fadedIn && song <= 0)
			break;
	}
}

// The card fades out to black (_titleCardFade.StartFade(0.5)) and goes (titleCardOut's, its screens for the test)
static void survCardOut(C3D_RenderTarget* top, TitleCard* tc)
{
	if (!tc)
		return;
	titleCardStartFade(top, tc);
	for (float t = TITLE_CARD_FADE; t > 0 && aptMainLoop();) {
		hidScanInput();
#ifdef SURVIVAL_TEST
		testScreen("titlecard");
#endif
		t -= FRAME_TIME;
		titleCardTick(tc, FRAME_TIME);
		audioTick(FRAME_TIME);
		drawTitleCardFrame(top, tc, 1 - (t > 0 ? t : 0) / TITLE_CARD_FADE);
	}
	titleCardDestroy(tc);
}

// SurvivalManager.LoadDimension (TravelToDimension's context switch): the last dimension's scene gone, the next one's
// title card made, the dimension loaded (behind the black), the card played and out, then StartContextFadeIn's music.
// False (*failed: what) if it couldn't load.
static bool survLoad(C3D_RenderTarget* top, Hud* hud, bool first, bool ticked, const char** failed)
{
	const LvlSurvivalDimension* d = &gSurvInfo.dims[gSurvInfo.currentDimension];
	holdWaitingGuest(gCoop);
	gSurvCardDimension = gSurvInfo.currentDimension;
	gSurvActive = false;
	gSurvival = NULL;
	freeRooms();
	if (gLevel.blob)
		levelFree(&gLevel);
	// (ContextManager.Loading from the switch on: the animations' sounds off while the dimension loads)
	gContextLoading = true;
	TitleCard* card = survCardMake(top, d->name);
	bool hadCard = card != NULL;
	dataDecodeBegin(); // (its textures decoded as the next ones are read; all done before the card's in)
	bool loaded = survLoadDimension(hud, first, failed);
	dataDecodeEnd();
	if (!loaded) {
		titleCardDestroy(card);
		return false;
	}
	survCardIn(top, card, ticked);
	survCardOut(top, card);
	// (the preload's sheets that didn't fit beside the card's, loaded now it's gone: behind the black)
	for (int i = 0; hadCard && i < gSheetSetCount; i++)
		if (gSheetSets[i].ok)
			animRetryFailedSheets(&gSheetSets[i].view);
	// (StartContextFadeIn: SurvivalContext.ContextFadeIn, the dimension's music)
	audioPlayMusic(d->music, d->musicIntro, true, false, 1);
	animResetLateLoads();
	return true;
}

// What the survival pause menu shows (MainHUD in survival: Quit Run; the session's time)
// SurvivalContext.Tick after the scene's objects and HUD: the scene's cameras (their shake) and spawner, then the
// manager and the session's time (in an arena). A frame's; a pause's resume's, held back from the frame that paused.
static void survAfterSceneTick(Scene* scene)
{
	if (!scene->frozeThisFrame) {
		stageUpdate(&gStages[0], FRAME_TIME);
		sceneTickSpawner(scene, FRAME_TIME);
	}
	survivalTick(&gSurv, FRAME_TIME);
	// (SurvivalContext.Tick: the session's time, in an arena)
	if (survivalIsInArena(&gSurv)) {
		gSurvInfo.sessionTime += FRAME_TIME;
		if (gSurvInfo.sessionTime > 3599.99f)
			gSurvInfo.sessionTime = 3599.99f;
	}
}

static PauseInfo survPauseInfo(void)
{
	PauseInfo info = { gSurvInfo.sessionTime, SURV_DIFFICULTY, false };
	info.survival = true;
	int me = gSurvLocal;
	bool alone = true;
	for (int k = 0; k < gPlayerCount; k++)
		if (k != me && gInSession[k])
			alone = false;
	bool open = gSurvInfo.kidsMode || !gSurv.data || gSurvInfo.waveCount <= gSurv.data->waveCountLock;
	info.partyUp = open && alone && me == 0 && (partyState() == PARTY_OFFLINE || partyIsHost());
	info.animSet = gSurvChrs[me] ? gSurvChrs[me]->animSet : NULL;
	info.heroPalette = gPlayerPalettes[me];
	return info;
}

// A frame of the survival context drawn: the stage, its objects (the portals too), the HUD's (the panel, the
// survival HUD), the pause menu, the fades
static void survDraw(C3D_RenderTarget* top, Hud* hud, const ScreenView* view, bool paused, float quitFade)
{
	Stage* st = &gStages[0];
	Scene* scene = &gScenes[0];
	const StageCamera* cam = &gCams[0];
	animSetSheetEvictor(evictEffectSheet);
	animNextFrame();
	gViewX = view->x;
	gPriorityDY = 2.0f * (float)st->hdr->playfieldH * (float)st->hdr->priorityCount; // (a render priority's step as a Y)
	gSurvForegroundAlpha = gSurv.foregroundAlpha;
	int actorCount = sceneActors(scene, gActors, STAGE_MAX_ACTORS);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	gfxSet3D(false);
	const uint8_t* bg = st->hdr->bgColor;
	C2D_TargetClear(top, C2D_Color32(bg[0], bg[1], bg[2], 255));
	C2D_SceneBegin(top);
	float drawX = view->x - scene->shakeOffsetX, drawY = view->y - scene->shakeOffsetY;
	memcpy(st->backgroundColor, scene->backgroundOverlay.output, 4);
	memcpy(st->foregroundColor, scene->foregroundOverlay.output, 4);
	stageDraw(st, drawX, drawY, cam->x + CAMERA_FRAME_W / 2.0f, cam->y + CAMERA_FRAME_H / 2.0f, gActors, actorCount);
	drawSurvivalPortalTexts(scene, drawX, drawY);
	drawCutsceneOverlays(scene, cam->x, cam->y, drawX, drawY);
	drawSpeechBubbles(scene, drawX, drawY);
	// Player.RenderOverlay and the camera's fader (the HUD view), then MainHUD.Render: the objects' RenderHUD (the
	// warnings, the markers, the camera's fader again: game.c drawObjectHUDs), its RadicalModeHUD's, then its HUD menu
	for (int k = 0; k < gPlayerCount; k++)
		if (gPlayersIn[k] && (k == 0 || gSurvHudOthers[k]))
			hudDrawOverlay(k == 0 ? hud : gSurvHudOthers[k], scene, &gPlayers[k], drawX, drawY);
	drawCameraFader(scene);
	drawObjectHUDs(scene, drawX, drawY);
	for (int k = 0; k < gPlayerCount; k++)
		if (gPlayersIn[k])
			drawRadicalModeHUD(&gPlayers[k], drawX, drawY, 0.9f);
	// MainHUD: the survival HUD (its parts kept to the 3DS screen's edges; what's over the arena where the camera's
	// frame has it), the panel, the boss bars, the RadicalMode group, the balloon title (none here)
	hudSurvivalDraw(hud, &gSurv, cam->x - view->x, cam->y - view->y);
	if (!gSurv.hud.hidden) {
		hudDraw(hud, scene, &gPlayer);
		for (int k = 1; k < gPlayerCount; k++) // (the panels in a row, P1's first: each in its place already)
			if (gSurvHudOthers[k] && gInSession[k])
				hudPanelDraw(gSurvHudOthers[k], 0, 0);
		for (int k = 0; k < gPlayerCount; k++)
			if (gPlayersIn[k])
				drawRadicalModeGroup(&gPlayers[k], drawX, drawY, 0.9f);
		hudDrawTop(hud);
	}
	hudSurvivalDrawCollapse(hud, &gSurv); // (the HUD menu's last: over all of it)
	if (paused)
		pauseDraw();
	if (gContextFade.state != FADER_FADED_IN) {
		const uint8_t* cc = gContextFade.color;
		C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(cc[0], cc[1], cc[2], (u8)(contextFadeIntensity() * 255.0f)));
	}
	// (GameContextManager.RenderUI: MainHUD.RenderOverFade, the crystal acquired and challenge level increased messages
	// again over the context's fade, the crystal meter's white one)
	hudSurvivalDrawOverFade(hud, &gSurv);
	if (quitFade >= 0)
		C2D_DrawRectSolid(0, 0, 1, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * (quitFade > 1 ? 1 : quitFade))));
	C3D_FrameEnd(0);
}

// A cutscene of the run's (SurvivalStoryIntro, SurvivalStoryEnding, SurvivalGameOverEnding: CutsceneContext's), their
// sounds' bank with it
static void survCutscene(C3D_RenderTarget* top, const char* name)
{
	Ending* e = endingCreate(name);
	if (!e)
		return;
	audioLoadBank("SurvivalCutscenes"); // (tools/pack_story_audio.py's: the three cutscenes' sounds)
	endingPreload(e);
	// (the bottom screen: the dimension's card's picture, the run's first's for its intro, its last's for its endings:
	// the run's dimension is cleared by then (GameInfo.OnGameOver, ReturnHome), so the last card shown's)
	int dim = gSurvInfo.currentDimension >= 0 ? gSurvInfo.currentDimension : gSurvCardDimension;
	if (dim >= 0 && dim < gSurvInfo.dimCount)
		bottomPictureCard(0, gSurvInfo.dims[dim].name);
	playCutscene(top, e);
}

// (a party's survival results: the host's buttons, and the guest's B (its Leave) as FRONTEND_GUEST_LEAVE)
static int survResultsStep(u32* down)
{
	NetInput in[NET_MAX_PLAYERS];
	int r = coopStep(gCoopMenu, in);
	int host = gCoopMenu->host, guest = 1 - host;
	*down = r > 0 ? (in[host].down & ~FRONTEND_GUEST_LEAVE) | ((in[guest].down & KEY_B) ? FRONTEND_GUEST_LEAVE : 0) : 0;
	return r;
}

// The run's end: the dimension's scene and everything of it gone (before the next context's menus)
static void survUnload(void)
{
	audioStopAll();
	audioStopMusic(0);
	gSurvActive = false;
	gSurvival = NULL;
	gMutationSetLoader = NULL;
	gEnemyRankOverlayLoader = NULL;
	gSurvivalCrystalHook = NULL;
	gSurvivalSaveHighestLevel = NULL;
	freeRooms();
	pauseFree();
	if (gLevel.blob)
		levelFree(&gLevel);
	freeSets(NULL, 0, NULL);
	audioFreeBanks();
	survivalPortalSetIconSets((const AnimSet*[SURV_ICONS_COUNT]){ NULL });
}

bool gameSurvival(C3D_RenderTarget* top, const char* animProject, int palette, GameSurvival* run, GameCoop* coop)
{
	run->ended = SURVIVAL_END_QUIT;
	gStory = false;
	gPickupStoryFound = NULL;
	gPickupStoryFind = NULL;
	// (a party's run: in step, its players; nothing left from what this 3DS played before, the other's is another)
	gSurvCoop = coop;
	gCoop = coop;
	gPlayerCount = coop ? coop->players : 1;
	gSurvLocal = coop ? coop->local : 0;
	const int local = gSurvLocal;
	coopGameStart(coop);
	for (int k = 0; k < SCENE_MAX_PLAYERS; k++)
		gInSession[k] = k < gPlayerCount && !(coop && (coop->left >> k & 1));
	gPastScoreTotal = 0;
	gameSnapStatics();
	survSnapStatics(true);
	const bool partyGame = coop != NULL; // (a party's run from its start; else a solo one, its pause able to make one)
	void* coopControls = coop ? coop->controls : NULL; // (the players' control options: every 3DS's own copy, alike)
	if (coopControls)
		snapAsset("coop controls", coopControls, sizeof(coop->controls));
	if (coop) {
		coop->ended = COOP_END_QUIT;
		gNetSession = 0;
		gNetWaitedTotal = 0;
		gPauseResumePending = false;
		fxForgetRandomized();
		coopTraceReset();
	}
	// (what the menus kept for an arcade or story game: the story intro's pictures, the menus' songs)
	endingDestroy(frontendTakeIntro());
	audioFreePreloadedMusic();
	consoleClear();
	Characters chars;
	void* attackBlob;
	static AttackList attacks; // (static: the scene and objects keep its address, the same on every 3DS)
	if (!loadCharacters(&chars) || !loadAttacks(&attackBlob, &attacks)) {
		printf("\x1b[31mCan't read " TMN_DATA_ROOT "characters.bin or attacks.bin.\x1b[0m\nSTART for menu.\n");
		free(chars.blob);
		survSnapStatics(false);
		gCoop = gSurvCoop = NULL;
		waitForStart();
		return false;
	}
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		if (strcmp(kFontNames[i], "NutshellNewsEmboss"))
			fontLoad(&gFonts[i], kFontNames[i]);
	loadButtonGlyphs();
	loadSpeechBubbles();
	const HudEnv hudEnv = { dataSet, sheetSet, fontNamed, preloadAllSheets, false, true, paletteOf };
	Hud* hud = hudCreate(&hudEnv);
	for (int k = 1; k < gPlayerCount; k++) // (a party's: the other players' HUDs, each its panel and what shows over it)
		gSurvHudOthers[k] = hudCreate(&hudEnv);
	audioInit();
	gPlaySoundHook = playSoundHook;
	gPlayerSetLoader = dataSet;
	gAudioHooks = &kAudioHooks;
	// The heroes picked (their animation folders), each in its palette, each player's save
	static int survCharacters[SCENE_MAX_PLAYERS];
	for (int k = 0; k < gPlayerCount; k++) {
		const char* project = coop ? coop->animProject[k] : animProject;
		int character = 0;
		char folder[40];
		snprintf(folder, sizeof(folder), "/%s/", project ? project : "");
		for (int i = 0; project && i < chars.hdr->count; i++)
			if (strstr(chars.chars[i].animSet, folder))
				character = i;
		gSurvChrs[k] = &chars.chars[character];
		survCharacters[k] = character;
		int pal = coop ? coop->palette[k] : palette;
		gPlayerPalettes[k] = pal > 0 ? pal : DEFAULT_PALETTE;
		gSurvSaves[k] = coop && k != local && coop->saves[k] ? coop->saves[k] : saveGet();
		gSurvCarrying[k] = gPlayersIn[k] = gSurvTracked[k] = false;
	}
	gSecondPlayerSet = gPlayerCount > 1 ? gSurvChrs[1]->animSet : NULL; // (its sounds' bank beside P1's)
	gSurvJoinEnv = (JoinEnv){ &chars, survCharacters, &attacks, hud, gSurvHudOthers, NULL, survJoinAddPlayer, survClosed,
	                          survSetPicking };
	gSurvClosedOut = false;
	gSurvChars = &chars;
	gSurvAttacks = &attacks;
	gDifficulty = SURV_DIFFICULTY;
	// (co-op: the host's shake option on both 3DSes, the camera's shake being the game's)
	gDisableCameraShake = coop ? coop->disableShake : !frontendShakingEnabled();
	gCharShakingEnabled = !gDisableCameraShake;
	gSurvivalCrystalHook = survCrystalHook;
	gSurvivalSaveHighestLevel = survSaveHighestLevel;
	// (Player.LoadPlayerInfo: this 3DS's player's; one joining picks its hero in the run)
	if (!strcmp(gSurvChr->name, "Casey") && !(coop && coop->joining))
		achievementUnlock(ACH_BEWARE_LAWBREAKERS);

	// CharacterSelect.StartSurvival: GameInfo.StartSurvival (the run's first dimension, its wave randomizer seeded from
	// the clock: a party's from its seed, alike on both 3DSes), the story intro the first time this session (a party's:
	// the host's session's)
	const char* failed = NULL;
	bool loaded = false;
	int skipToLevel = coop ? coop->skipToLevel : run->skipToLevel;
	{
		// (every dimension's level has the dimension list and settings: the first one's read for them)
		void* any = readLevel("level/Survival_Paradox.lvl", NULL);
		const LvlHeader* lh = any;
		if (any && lh->survivalOffset) {
			memset(&gSurvInfo, 0, sizeof(gSurvInfo));
			gSurvCardDimension = -1;
			survivalInfoStart(&gSurvInfo, (const LvlSurvival*)((const uint8_t*)any + lh->survivalOffset),
			                  coop ? (int)(coop->seed & 0x7FFFFFFF) : (int)(osGetTime() & 0x7FFFFFFF), -1, skipToLevel);
			loaded = true;
		}
		if (any)
			linearFree(any);
	}
	if (!loaded) {
		failed = "level/Survival_Paradox.lvl";
	} else if (coop && coop->joining) {
		gSurvInfo.currentDimension = coop->stage; // (the host's dimension: its state taken in once it's loaded)
	} else if (coop ? coop->survivalIntro : !gSurvSeenIntro) {
		gSurvSeenIntro = true; // (GameInfo.StartSurvival)
		survCutscene(top, "SurvivalStoryIntro"); // (a party's: in step, the host's skip)
		if (coop && coop->ended != COOP_END_QUIT) // (the other 3DS gone meanwhile)
			loaded = false;
	}
	dataUseVideoMemory(true);
	if (loaded) {
		consoleClear();
		printf("Loading...\n");
		// (the switch to it: its last update (the load) drawn already, black, by a front end or the intro cutscene: the
		// card's first tick that one's; owed: the card's first frame is it; none: black while it loads)
		int switchFrame = frontendTakeSwitch();
		if (switchFrame == 1)
			frontendFinishSwitch();
		if (switchFrame == 0) {
			frameBegin2D();
			C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
			C2D_SceneBegin(top);
			C3D_FrameEnd(0);
		}
		if (coop) { // (the load's own draws alike on every 3DS)
			gNetSession++;
			coopSeed(coop, 0);
		}
		loaded = survLoad(top, hud, true, switchFrame == 1, &failed);
		if (coop && loaded)
			coopLoadDone(coop);
		if (loaded) { // (the pause menu's, so pausing loads nothing; in the linear heap. Before a joining 3DS takes the
			          // host's state in: the front end's heroes with it, what its player picks from)
			dataUseVideoMemory(false);
			PauseInfo info = survPauseInfo();
			pausePreload(fontNamed, &info);
			dataUseVideoMemory(true);
		}
		if (coop && loaded && coop->joining) { // (joining the host's run as it goes: its state in place of this load's)
			if (!joinerReceiveState(coop)) {
				loaded = false;
				coop->ended = COOP_END_LOST;
			} else {
				survArenaStarted(NULL); // (the arena the host's in: its background's pieces shown, its sheets; drawing only)
				hudStart(hud, &gScenes[0], &gPlayer);
				hudSurvivalStart(hud, &gSurv);
				joinerFinish(&gSurvJoinEnv, coop, &gScenes[0]);
				gJoinReadySession = gNetSession;
			}
		}
	}
	if (loaded) {
		if (!titleCardBottomShown()) { // (the bottom screen's picture stays)
			consoleClear();
			dataPrintMemoryFree();
		}
		playlogSetContext("Survival");
		playlogNewStage();
		playlogNote("start: survival, %s%s%s, dimension %s, level %d", gSurvChrs[0]->name, gPlayerCount > 1 ? " + " : "",
		            gPlayerCount > 1 ? gSurvChrs[1]->name : "", gSurvInfo.dims[gSurvInfo.currentDimension].name,
		            gSurvInfo.level);
		if (coop)
			playlogNote("co-op survival: player %d of %d, seed %08lx", local + 1, gPlayerCount, (unsigned long)coop->seed);
		playlogMemoryReport();
		playlogOtherMemory();
		playlogFlush();
		animSetLateLogging(true);
		if (!titleCardBottomShown())
			consoleClear(); // (the bottom screen empty in play, without its picture)
	} else if (coop && coop->ended != COOP_END_QUIT) {
		// (the other 3DS left during the intro: nothing to say here, the menus will)
	} else {
		consoleClear();
		printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "survival");
		printf("Graphics memory free: %.1f MB\nSTART to go on.\n", linearSpaceFree() / 1048576.0f);
		playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "survival",
		            linearSpaceFree() / 1048576.0f);
		if (coop) { // (the other 3DS's waiting for this one: it's told)
			netplayStart(&gNet, &coop->link, gNetSession, coop->local, coop->players, netNowMs());
			netplaySendQuit(&gNet);
			coop->ended = COOP_END_LEFT;
		}
	}

	ScreenView view = { 0 };
	if (loaded)
		viewUpdate(&view, &gCams[0], &gStages[0], NULL, true);
	bool paused = false, closing = false;
	bool survResumePending = false; // (the frame that paused: its scene's PostTick and the rest still to come)
	float quitFade = -1;
	bool quitRun = false; // (the pause menu's Quit Run: the main menu's context starts on its title)
	int leave = -1; // (SURVIVAL_LEAVE_*: where the context's switch went)
	bool coopGone = false; // (a party's: the other 3DS left, or the two went different ways)
	bool coopQuit = false; // (this 3DS left the game: its Quit Run, its fade its own)
	float oldStickX = 0, oldStickY = 0;
	int logWriteIn = 0;
	u64 lastFrameEnd = svcGetSystemTick();
	static NetInput netIn[NET_MAX_PLAYERS];
	const HudEnv* survHudEnv = &hudEnv;
	while (loaded && leave < 0 && !(closing = !aptMainLoop())) {
		// (the party's host, a place free in the run, or a solo run with a party made from its pause: a guest that's
		// picked its hero taken in, while the run's still open to one: its first waves, SurvivalInfo.IsLocked's)
		if (partyIsHost() && partyState() != PARTY_OFFLINE && (coop ? !coop->joining && coop->local == 0 && !coopQuit : true)) {
			int place = coop ? -1 : 1;
			for (int k = 1; coop && k < gPlayerCount; k++)
				if (!gInSession[k])
					place = k;
			if (place == 1) {
				static int saveIn;
				if (--saveIn <= 0) { // (this 3DS's save as it is now, for a joining player's 3DS: its heroes' crystals)
					partySetSave(saveGet(), sizeof(SaveGame));
					saveIn = 30;
				}
				bool open = gSurvInfo.kidsMode || !gSurv.data || gSurvInfo.waveCount <= gSurv.data->waveCountLock;
				if (!open) // (past the waves it takes players in: for good, a guest waiting for it sent away, told so first)
					partyTurnAway();
				partyInGame(open);
				PartyMember guest;
				PlayerControls guestControls;
				if (open && partyJoinWanted(&guest, &guestControls) && survJoinSafe(quitFade)) {
					if (paused) { // (its pause menu closed, the frame it held back not to come: alike on both 3DSes)
						pauseClose();
						paused = false;
						survResumePending = false;
					}
					if (!coop) { // (a solo run: from here a party's)
						coop = joinOpenCoop(hud, gSurvHudOthers, survHudEnv, &gScenes[0]);
						gSurvCoop = coop;
						gSurvLocal = 0;
					}
					hostTakeJoin(&gSurvJoinEnv, coop, &gScenes[0], gSurvInfo.currentDimension, place, &guest, &guestControls);
				}
			}
		}
		if (coop && gJoinReadySession) { // (the joining 3DS: in, its JOIN_READY said till the host's first inputs come)
			if (gNetSession == gJoinReadySession && gNet.have[coop->host] <= NET_INPUT_DELAY)
				joinSend(coop, gJoinReadySession, JOIN_READY, 0, 0);
			else
				gJoinReadySession = 0;
		}
		hidScanInput();
		testScreen(gSurv.hud.collapseActive ? "collapse" : "survival"); // (the game over's collapse: shots every 10 frames)
#ifdef SURVIVAL_TEST
		// (the self-running test: with sdmc:/3ds/TMN3DS/test_gameoverending there, the run left at once the way a game
		// over after the final boss leaves it: that ending's cutscene, then the results)
		static int goEnding = -1;
		if (goEnding < 0) {
			FILE* t = fopen(TMN_DATA_ROOT "test_gameoverending", "rb");
			goEnding = t != NULL;
			if (t)
				fclose(t);
		}
		if (goEnding) {
			leave = SURVIVAL_LEAVE_GAME_OVER_ENDING;
			break;
		}
#endif
		u32 down = hidKeysDown(), held = hidKeysHeld();
		// Co-op: the frame's inputs, every player's (this 3DS's sent); the game holds until they're all in, the screen
		// as it was
		if (coop && !coopQuit) {
			int r = coopStep(coop, netIn);
			if (r < 0) {
				coopGone = true;
				break;
			}
			if (r == 0) {
				gspWaitForVBlank();
				continue;
			}
			for (int k = 0; k < gPlayerCount; k++) // (one picking its hero: its panel doesn't pause, StateSelectCharacter)
				if (picking(k)) {
					netIn[k].down &= ~(u32)KEY_START;
					netIn[k].held &= ~(u32)KEY_START;
				}
			down = netAll(netIn, false); // (START from anyone pauses)
			held = netAll(netIn, true);
			for (int k = 0; k < gPlayerCount; k++)
				if (gInSession[k] && !netplayIn(&gNet, k, gNet.frame - 1)) {
					if (gSurvActive) {
						coopPlayerLeft(&gScenes[0], k);
					} else { // (between dimensions: out of the next one's PlayerManager)
						gInSession[k] = false;
						gPastScoreTotal += gSurvCarrying[k] && !picking(k) ? gSurvCarry[k].score : 0;
						coop->picking &= ~(1u << k);
					}
					hudPanelLeave(k ? gSurvHudOthers[k] : hud);
					if (paused && gPausedBy == k) { // (its pause menu: this player's now, the game paused still)
						PauseInfo info = survPauseInfo();
						pauseClose();
						paused = pauseOpen(fontNamed, &info);
						gPausedBy = local;
					}
				}
		}
		Scene* scene = &gScenes[0];
		float tickMs = 0;
		if (quitFade >= 0) {
			// (the pause menu's Quit Run: SwitchToContext(main menu, 1 s, black, the music fading with it), the run no
			// longer ticked, the pause menu under the fade; faded out, the switch: the next context's load, its audio
			// tick and frame that context's)
			if (survivalContextFrame(&gSurvRun, FRAME_TIME) == SURVIVAL_FRAME_SWITCH) {
				frontendGameSwitched();
				pauseClose();
				paused = false;
				leave = SURVIVAL_LEAVE_MAIN_MENU;
				continue;
			}
			audioTick(FRAME_TIME);
		} else if (paused) {
			if (logWriteIn > 0 && --logWriteIn == 0)
				playlogFlush();
			PauseInfo info = survPauseInfo();
			pauseSetWhose(!coop ? PAUSE_ALONE : gPausedBy == local ? PAUSE_OURS : PAUSE_THEIRS);
			int r = pauseUpdate(coop ? netIn[gPausedBy].down : down, &info);
			hudPausedTick(hud, pauseInPausedState(), FRAME_TIME);
			if (!coop) { // (co-op: the host's, as the run started)
				gDisableCameraShake = !frontendShakingEnabled();
				gCharShakingEnabled = frontendShakingEnabled();
			}
			scene->disableCameraShake = gDisableCameraShake;
			if (r == PAUSE_RESUME) {
				pauseClose();
				paused = false;
				// (MainHUD's tick unpaused the scene: Scene2d.Tick's PostTick and cameras then, then SurvivalContext's
				// manager and the session's time, held back from the frame that paused)
				if (survResumePending) {
					survResumePending = false;
					scenePostTick(scene, FRAME_TIME);
					survAfterSceneTick(scene);
				}
			} else if (r == PAUSE_QUIT && coop && gPausedBy != local) {
				// (the other player's Quit Run: its 3DS leaves the game (Disconnect), its inputs from the next frame on
				// none; the menu stays, this player's now)
				coopDrop(coop, gPausedBy, gNet.frame);
				pauseClose();
				paused = pauseOpen(fontNamed, &info);
				gPausedBy = local;
			} else if (r == PAUSE_QUIT) { // (ConfirmedReturnToMainMenu: the main menu's context, on its title)
				quitFade = 0;
				quitRun = true;
				survivalContextSwitch(&gSurvRun, SURVIVAL_LEAVE_MAIN_MENU, SURV_QUIT_FADE);
				if (coop) { // (this 3DS leaves the game (Disconnect): the other told now, its fade its own)
					coop->ended = COOP_END_MENU;
					netplaySendQuit(&gNet);
					coopQuit = true;
					pauseSetWhose(PAUSE_ALONE);
				}
			}
			audioTick(FRAME_TIME);
		} else {
			// MainHUD.CanMenuPause (not in the survival fades, not in its game over, the level not completed): START
			// pauses in this frame's HUD tick, after the scene's objects (co-op: the first player whose START it was)
			bool pauseRequest = (down & KEY_START) && survivalCanPause(&gSurv);
			if (coop && pauseRequest)
				for (int k = gPlayerCount - 1; k >= 0; k--)
					if (netIn[k].down & KEY_START)
						gPausedBy = k;
			u64 tickStart = svcGetSystemTick();
			if (!coop) {
				float sx, sy;
				readStick(&sx, &sy);
#ifdef SURVIVAL_TEST
				testBotInput(scene, gPlayersIn[0] ? &gPlayer : NULL, &held, &down, &sx, &sy);
#endif
				static PlayerInput in; // (playerSetInput keeps a pointer)
				in = inputFrom(held, down, sx, sy, &oldStickX, &oldStickY);
				if (gPlayersIn[0])
					playerSetInput(&gPlayer, &in);
			} else { // (each player's own)
				static PlayerInput ins[SCENE_MAX_PLAYERS];
				for (int k = 0; k < gPlayerCount; k++) {
					float kx, ky;
					stickFromCircle(netIn[k].cx, netIn[k].cy, &kx, &ky);
					ins[k] = inputFrom(netIn[k].held, netIn[k].down, kx, ky, &gNetOldX[k], &gNetOldY[k]);
					if (gPlayersIn[k])
						playerSetInput(&gPlayers[k], &ins[k]);
				}
			}
			// ContextManager.Tick (survivalContextFrame), SurvivalContext.Tick (the scene, then the manager), then
			// PlayerManager's and GameInfo's (SurvivalInfo.Tick)
			int fr = survivalContextFrame(&gSurvRun, FRAME_TIME);
			if (fr == SURVIVAL_FRAME_SWITCH) {
				if (gSurvRun.next != SURVIVAL_LEAVE_DIMENSION) {
					// (its last update, the next context's load: its audio tick and frame that one's, once loaded)
					frontendGameSwitched();
					leave = gSurvRun.next;
					continue;
				}
				// The context's switch (TravelToDimension): the old one's gone (the players' PlayerInfo kept), the
				// next dimension's level and stage loaded, its context's Init, Reset, DoneLoading; ContextManager.Tick
				// goes on with its fade and the new context's tick
				for (int k = 0; k < gPlayerCount; k++)
					survKeepPlayer(k, false);
				animSetLateLogging(false);
				playlogNote("dimension %s, level %d", gSurvInfo.dims[gSurvInfo.currentDimension].name, gSurvInfo.level);
				playlogFlush();
				consoleClear(); // (the bottom screen: the loading line, as the first dimension's)
				printf("Loading...\n");
				if (coop) { // (the load's own draws alike on every 3DS)
					gNetSession++;
					coopSeed(coop, 0);
				}
				if (!survLoad(top, hud, false, false, &failed)) { // (the switch's last update owed: the card's)
					consoleClear();
					printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "the dimension");
					printf("Graphics memory free: %.1f MB\nSTART to go on.\n", linearSpaceFree() / 1048576.0f);
					playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "the dimension",
					            linearSpaceFree() / 1048576.0f);
					if (coop) { // (the other 3DS's waiting for this one: it's told)
						netplayStart(&gNet, &coop->link, gNetSession, coop->local, coop->players, netNowMs());
						netplaySendQuit(&gNet);
						coop->ended = COOP_END_LEFT;
					}
					loaded = false;
					break;
				}
				if (coop) // (the dimension's lockstep from its first frame: every 3DS's first inputs empty)
					coopLoadDone(coop);
				if (!titleCardBottomShown())
					consoleClear(); // (empty again in play, without its picture)
				playlogMemoryReport();
				playlogOtherMemory();
				playlogFlush();
				animSetLateLogging(true);
				scene = &gScenes[0];
				viewUpdate(&view, &gCams[0], &gStages[0], NULL, true);
				contextFadeTick(FRAME_TIME);
				fr = gSurvRun.loadingState != SURV_CONTEXT_FADE_OUT ? SURVIVAL_FRAME_TICK : SURVIVAL_FRAME_FADE_OUT;
			}
			bool pausing = false;
			if (fr == SURVIVAL_FRAME_TICK) {
				sceneTickColorOverlays(scene, FRAME_TIME);
				scene->skipPostTick = pauseRequest;
				sceneTick(scene, FRAME_TIME);
				scene->skipPostTick = false;
				pausing = pauseRequest && !scene->frozeThisFrame;
				// (the players, pooled objects: out of the scene's list once inactive (the arena's cleanup); their
				// PlayerInfo keeps HP, lives, score for their next spawn)
				for (int k = 0; k < gPlayerCount; k++)
					if (gPlayersIn[k] && gPlayers[k].c.obj.disposed)
						survKeepPlayer(k, true);
				if (!pausing) // (paused: the rest at the resume)
					survAfterSceneTick(scene);
			}
			survivalInfoTick(&gSurvInfo, &gSurv, FRAME_TIME);
#ifdef SURVIVAL_TEST
			// (the self-running test: the lives topped up until the final boss is beaten, so the bot sees every
			// dimension; then they run out, for the game over's ending. With sdmc:/3ds/TMN3DS/test_nolives there, never:
			// a game over in the first arenas)
			static int noLives = -1;
			if (noLives < 0) {
				FILE* t = fopen(TMN_DATA_ROOT "test_nolives", "rb");
				noLives = t != NULL;
				if (t)
					fclose(t);
			}
			if (!coop && !noLives && gPlayersIn[0] && !gSurvInfo.hasDefeatedFinalBoss && gPlayer.lifeCount < 3)
				gPlayer.lifeCount = 9;
#endif
			audioTick(FRAME_TIME);
			viewUpdate(&view, &gCams[0], &gStages[0], gPlayersIn[local] ? &gPlayers[local] : NULL, false);
			enemyChromeDomeRender(scene);
			playerMutationRender(scene);
			if (fr == SURVIVAL_FRAME_TICK && !scene->frozeThisFrame) { // (MainHUD.Tick: not in a freeze frame)
				// (each HUD's button flashes: its player's own buttons)
				u32 d0 = coop ? netIn[0].down : down;
				hudButtonsPressed(hud, (d0 & KEY_A) != 0, (d0 & KEY_X) != 0, (d0 & BUTTON_TAUNT) != 0);
				hudTick(hud, scene, &gPlayer, &gCams[0], false, FRAME_TIME);
				for (int k = 1; k < gPlayerCount; k++)
					if (gSurvHudOthers[k] && gInSession[k]) {
						if (picking(k)) { // (its hero being picked in its panel: the same on both 3DSes)
							if (joinPickTick(&gSurvJoinEnv, scene, k, netIn[k].down) < 0) {
								// (the run closed to joining meanwhile: PlayerManager.RemovePlayer, this frame on both 3DSes.
								// The other 3DS's player out of the game, the next frame's tick without it; this 3DS's: it
								// leaves the run, the menus saying why)
								if (k != local) {
									coopDrop(coop, k, gNet.frame);
									coopPlayerLeft(&gScenes[0], k);
									hudPanelLeave(gSurvHudOthers[k]);
									if (partyIsHost())
										partyGuestGone();
								} else if (!coopQuit) {
									playlogNote("join: the run closed to joining before the hero was picked: leaving it");
									gSurvClosedOut = true;
									quitFade = 0;
									quitRun = true;
									survivalContextSwitch(&gSurvRun, SURVIVAL_LEAVE_MAIN_MENU, SURV_QUIT_FADE);
									coop->ended = COOP_END_MENU;
									netplaySendQuit(&gNet);
									coopQuit = true;
								}
							}
						} else {
							hudButtonsPressed(gSurvHudOthers[k], (netIn[k].down & KEY_A) != 0, (netIn[k].down & KEY_X) != 0,
							                  (netIn[k].down & BUTTON_TAUNT) != 0);
							hudPanelInScene(gSurvHudOthers[k], gPlayersIn[k]);
						}
						hudPlayerTick(gSurvHudOthers[k], &gPlayers[k], 80.0f * (float)k, 0, FRAME_TIME);
					}
			}
			hudSurvivalTick(hud, &gSurv, FRAME_TIME);
			if (pausing) { // (MainHUD.Paused: the pause menu)
				PauseInfo info = survPauseInfo();
				bool logging = animSetLateLogging(false);
				const char* last;
				int late = animLateLoads(&last);
				char saved[96];
				snprintf(saved, sizeof(saved), "%s", last);
				paused = pauseOpen(fontNamed, &info);
				animSetLateLoads(late, saved);
				animSetLateLogging(logging);
				logWriteIn = PAUSE_LOG_WRITE_FRAMES;
				survResumePending = paused;
			}
			tickMs = (svcGetSystemTick() - tickStart) / (float)CPU_TICKS_PER_MSEC;
		}
		if (coop && !coopQuit && gNet.frame > 0)
			coopTraceFrame(&gScenes[0], netIn, gNet.frame - 1, paused);
		// (co-op: every NET_PRINT_EVERY frames, the game's fingerprint, checked against the other 3DS's)
		if (coop && !coopQuit && gNet.frame > 0 && (gNet.frame - 1) % NET_PRINT_EVERY == 0)
			netplayPrint(&gNet, gNet.frame - 1, coopFingerprint(&gScenes[0]));
		survDraw(top, hud, &view, paused, -1); // (Quit Run's fade: ContextManager's, drawn with it)
		u64 now = svcGetSystemTick();
		float frameMs = (now - lastFrameEnd) / (float)CPU_TICKS_PER_MSEC;
		lastFrameEnd = now;
		playlogFrame(tickMs, C3D_GetProcessingTime(), C3D_GetDrawingTime(), frameMs,
		             paused ? "paused" : quitFade >= 0 ? "quitting" : "play", gPlayers[local].c.obj.pos.x,
		             gPlayers[local].c.obj.pos.y);
	}
	animSetLateLogging(false);
	if (paused)
		pauseClose();
	pauseSetWhose(PAUSE_ALONE);
	playlogNote("left survival (%d)%s", leave, coopGone ? ", the party's game over" : "");
	playlogFlush();
	// The run's results (its score and time, each hero's crystals then and now), before everything of it goes
	SurvivalResults results = { 0 };
	results.players = 0;
	results.local = 0;
	for (int k = 0; k < gPlayerCount; k++) {
		if (!gInSession[k] || picking(k)) // (ApplyArenaEndSurvivalStats: PlayerManager's players; one that left, its score the past
			continue;                    // total's; SurvivalResultsMenu: one with no hero picked, none)
		if (k == local)
			results.local = results.players;
		SurvivalResultsPlayer* rp = &results.player[results.players++];
		snprintf(rp->character, sizeof(rp->character), "%s", gSurvChrs[k]->name);
		const char* proj = strstr(gSurvChrs[k]->animSet, "Players/");
		snprintf(rp->animProject, sizeof(rp->animProject), "%.*s", proj ? (int)strcspn(proj + 8, "/") : 0, proj ? proj + 8 : "");
		rp->palette = gPlayerPalettes[k];
		rp->score = gPlayersIn[k] ? gPlayers[k].score : gSurvCarrying[k] ? gSurvCarry[k].score : 0;
		const uint8_t* now = saveHeroCrystals(gSurvSaves[k], gSurvChrs[k]->name);
		for (int i = 0; i < SAVE_SURVIVAL_DIMENSIONS; i++) {
			rp->crystals[i] = now ? now[i] : 0;
			rp->startingCrystals[i] = gSurvTracked[k] ? gSurvStartCrystals[k][i] : rp->crystals[i];
		}
	}
	memcpy(results.character, results.player[results.local].character, sizeof(results.character));
	if (coop)
		memcpy(results.animProject, results.player[results.local].animProject, sizeof(results.animProject));
	else
		snprintf(results.animProject, sizeof(results.animProject), "%s", animProject ? animProject : "");
	results.palette = gPlayerPalettes[local];
	results.score = gPastScoreTotal; // (GameInfo.SurvivalScore: every player's, the session's, and SurvivalPastScoreTotal)
	for (int k = 0; k < results.players; k++)
		results.score += results.player[k].score;
	results.time = gSurvInfo.sessionTime;
	results.level = gSurvInfo.level;
	results.success = gSurvInfo.success;
	memcpy(results.crystals, results.player[results.local].crystals, sizeof(results.crystals));
	memcpy(results.startingCrystals, results.player[results.local].startingCrystals, sizeof(results.startingCrystals));
	bool success = gSurvInfo.success;
	survUnload();
	saveAchievements();
	saveWrite();
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontFree(&gFonts[i]);
	hudDestroy(hud);
	for (int k = 1; k < SCENE_MAX_PLAYERS; k++) {
		hudDestroy(gSurvHudOthers[k]);
		gSurvHudOthers[k] = NULL;
	}
	freeButtonGlyphs();
	freeSpeechBubbles();
	if (!loaded && !closing && !coop)
		waitForStart();
	gContextLoading = false; // (the screens after it: not this context's)
	// Where the run went: ReturnHome's story ending, or the game over's ending after the final boss, then the results
	// (SurvivalResultsMenu: Try Again, the character select; Abandon, the main menu); the pause menu's Quit Run, the
	// main menu. A party's: the endings in step (the host's skip), the results' choice the host's (a guest's Leave its
	// own); the other 3DS gone: the menus, with what happened
	if (!closing && !coopGone && (leave == SURVIVAL_LEAVE_RESULTS || leave == SURVIVAL_LEAVE_GAME_OVER_ENDING)) {
		if (leave == SURVIVAL_LEAVE_GAME_OVER_ENDING)
			survCutscene(top, "SurvivalGameOverEnding");
		else if (success)
			survCutscene(top, "SurvivalStoryEnding");
		if (coop && coop->ended != COOP_END_QUIT) {
			coopGone = true; // (the other 3DS gone during the ending)
		} else {
			if (coop) { // (the results in step: their own session; the host's buttons, the guest's Leave)
				gameCoopBegin(coop, 0x30000000u | gNetSession);
				gCoopMenu = coop;
				frontendSetCoopInput(survResultsStep);
			}
			int r = frontendSurvivalResults(top, &results);
			frontendSetCoopInput(NULL);
			run->ended = r == 0 ? SURVIVAL_END_TRY_AGAIN : r == 1 ? SURVIVAL_END_MAIN_MENU : SURVIVAL_END_QUIT;
			closing = r < 0;
			if (coop && coop->ended == COOP_END_QUIT) // (Try Again: the party's character select; Abandon or Leave: the main menu)
				coop->ended = r == 0 ? COOP_END_SELECT_HERO : r == 1 ? COOP_END_MENU : COOP_END_QUIT;
		}
	} else if (!closing && !coopGone) {
		run->ended = quitRun ? SURVIVAL_END_TITLE : SURVIVAL_END_MAIN_MENU;
		if (coop && coop->ended == COOP_END_QUIT)
			coop->ended = quitRun ? COOP_END_MENU : COOP_END_LEFT;
	}
	if (coopGone) // (the other 3DS left, gave up or went its own way: the main menu, with what happened)
		run->ended = SURVIVAL_END_MAIN_MENU;
	if (coop && gSurvClosedOut && coop->ended == COOP_END_MENU) // (closed to joining as it picked: the menus say so)
		coop->ended = COOP_END_CLOSED;
	if (coop && closing)
		coop->ended = COOP_END_QUIT;
	gPlaySoundHook = NULL;
	gAudioHooks = NULL;
	audioStopAll();
	audioExit();
	snapAssetForget(attackBlob);
	snapAssetForget(chars.blob);
	snapAssetForget(gOpenCoop.controls);
	snapAssetForget(coopControls);
	survSnapStatics(false);
	if (!partyGame && partyState() != PARTY_OFFLINE) // (a party made in this solo run: over with it)
		partyLeave();
	gOpenCoop.started = false;
	free(attackBlob);
	free(chars.blob);
	gSurvChars = NULL;
	for (int k = 0; k < SCENE_MAX_PLAYERS; k++) {
		gSurvChrs[k] = NULL;
		gSurvSaves[k] = NULL;
	}
	gSecondPlayerSet = NULL;
	gSurvCoop = NULL;
	gCoop = NULL;
	gSurvJoinEnv = (JoinEnv){ 0 };
	gSurvLocal = 0;
	gPlayerCount = 1;
	dataUseVideoMemory(false);
	consoleClear();
	return !closing;
}
