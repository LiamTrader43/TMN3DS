// ---- Survival (GameMode.Survival: SurvivalContext, one dimension's scene at a time) ----
// (game.c's, included at its end: its loaders, its drawing and its pause menu. tools/scene_test runs the same frames
// against the real engine: what's here is what it does, plus the loading, the drawing and the menus around it.)

#define SURV_DIFFICULTY 1     // (MainMenu's Survival Start Game: DifficultySetting Normal)
#define SURV_QUIT_FADE  1.0f  // (ConfirmedReturnToMainMenu: SwitchToContext(main menu, 1 s, black))

static SurvivalInfo         gSurvInfo;
static Survival             gSurv;
static SurvivalContextRun   gSurvRun;
static const Characters*    gSurvChars;
static const TchrCharacter* gSurvChr;
static const AttackList*    gSurvAttacks;
static const AnimSet*       gSurvPlayerSet;
static bool                 gSurvPlayerAdded; // (the pooled player in the scene: SpawnPlayer to its cleanup)
static bool                 gSurvCarrying;    // (its PlayerInfo kept from an earlier spawn: HP, lives, score)
static PlayerCarry          gSurvCarry;
static bool                 gSurvSeenIntro;   // GameInfo.HasSeenSurvivalIntro (the session's)
static int                  gSurvCardDimension = -1; // (the last dimension whose card was shown: the endings' picture)
static bool                 gSurvTracked;     // SurvivalInfo.SetupCrystalTracker: the hero's crystals at its first one
static uint8_t              gSurvStartCrystals[SAVE_SURVIVAL_DIMENSIONS];
static float                gSurvForegroundAlpha = 1; // (SetForegroundAlpha's, as the stage draws it; gSurvActive:
                                                       // a survival dimension is what's drawn, gSurvStage its stage)

// Scene2d.SpawnPlayer: the hero's pooled player (POOLED_<character>_000), set up as the harness does: Init each time,
// its class, at the run's first spawn the survival power level's bonuses (the hero's crystals), after that the player
// info it had (its pushback factor as it is: the same pooled object, no Init of it on a respawn)
static bool survSpawnPlayer(Scene* s, int id, Vec3 pos, bool forced, void* ctx)
{
	(void)ctx;
	if (id != 0 || gSurvPlayerAdded)
		return false;
	if (gSurvCarrying && gSurvCarry.keepsPushback)
		gSurvCarry.pushbackSpeedFactor = gPlayer.c.pbSpeedFactor;
	playerInit(&gPlayer, gSurvChr, &gSurvChars->hdr->settings, gSurvPlayerSet, gSurvAttacks, s, NULL, NULL);
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, gSurvChr->name);
	if (cls)
		playerSetClass(&gPlayer, cls);
	if (!gSurvCarrying)
		playerSetSurvivalStats(&gPlayer, gSurv.data, saveHeroCrystalTotal(saveGet(), gSurvChr->name), gSurvInfo.kidsMode);
	else
		playerApplyCarry(&gPlayer, &gSurvCarry);
	playerLinkMessages(&gPlayer);
	playerSpawn(&gPlayer, pos.x, pos.y, pos.z, forced);
	gPlayer.c.obj.pooled = true;
	gSurvPlayerAdded = true;
	gPlayerIn = true;
	return true;
}

static void survHudTick(Scene* s, float dt, void* ctx) { (void)s; survivalHudTick(ctx, dt); }
static void survSwitch(void* ctx, int where, float duration) { (void)ctx; survivalContextSwitch(&gSurvRun, where, duration); }
static void survPlayMusic(void* ctx, const char* music, const char* intro)
{
	(void)ctx;
	audioPlayMusic(music, intro, true, false, 1);
}
// GameInfo.OnGameOver's ApplyArenaEndSurvivalStats (the session's time is counted as it goes: SurvivalContext.Tick)
static void survOnGameOver(void* ctx) { (void)ctx; }

// GamePlayerInfo.AddSurvivalCrystals (the hero's, in the save: a save requested), its CrystalTracker set up first
static void survCrystalHook(Player* p, int dimension)
{
	(void)p;
	uint8_t* c = saveHeroCrystals(saveGet(), gSurvChr->name);
	if (!c || dimension < 0 || dimension >= SAVE_SURVIVAL_DIMENSIONS)
		return;
	if (!gSurvTracked) {
		memcpy(gSurvStartCrystals, c, sizeof(gSurvStartCrystals));
		gSurvTracked = true;
	}
	c[dimension] = c[dimension] < 255 ? (uint8_t)(c[dimension] + 1) : 255;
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
	freeSets(blob, blob ? gReadLevelSize : 0, gSurvChr->animSet);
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
	// The sounds first (a bank is one big block), every sound's state fresh
	audioResetAll();
	loadLevelBanks(levelPath, gSurvChr->animSet);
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
	gSurvPlayerAdded = false;
	gPlayerIn = false;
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
	                      .onGameOver = survOnGameOver, .arenaStarted = survArenaStarted };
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
	if (first) { // (the player set up once, out of the scene: the HUD's panel reads it until it's spawned)
		playerInit(&gPlayer, gSurvChr, &gSurvChars->hdr->settings, gSurvPlayerSet, gSurvAttacks, scene, NULL, NULL);
		scene->objectCount--;
		scene->playerCount--;
		if (!scene->started)
			scene->levelCount--;
		playerSetSurvivalStats(&gPlayer, sv, saveHeroCrystalTotal(saveGet(), gSurvChr->name), gSurvInfo.kidsMode);
	}
	// (its class from this level: the HUD's panel reads the hero's profile (name, panel set) through it before it's
	// spawned; playerInit's is an empty default, and a carried player's points into the last dimension's level, freed)
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, gSurvChr->name);
	if (cls)
		playerSetClass(&gPlayer, cls);
	preloadPlayer(&gLevel, scene, &gPlayer, gSurvPlayerSet, false);
	stageLoadAnimSets(st);
	hudStart(hud, scene, &gPlayer); // (each dimension's scene its own MainHUD)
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
	if (gSurvPlayerAdded)
		hudDrawOverlay(hud, scene, &gPlayer, drawX, drawY);
	drawCameraFader(scene);
	drawObjectHUDs(scene, drawX, drawY);
	if (gSurvPlayerAdded)
		drawRadicalModeHUD(&gPlayer, drawX, drawY, 0.9f);
	// MainHUD: the survival HUD (its parts kept to the 3DS screen's edges; what's over the arena where the camera's
	// frame has it), the panel, the boss bars, the RadicalMode group, the balloon title (none here)
	hudSurvivalDraw(hud, &gSurv, cam->x - view->x, cam->y - view->y);
	if (!gSurv.hud.hidden) {
		hudDraw(hud, scene, &gPlayer);
		if (gSurvPlayerAdded)
			drawRadicalModeGroup(&gPlayer, drawX, drawY, 0.9f);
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

bool gameSurvival(C3D_RenderTarget* top, const char* animProject, int palette, GameSurvival* run)
{
	run->ended = SURVIVAL_END_QUIT;
	gStory = false;
	gPickupStoryFound = NULL;
	gPickupStoryFind = NULL;
	// (what the menus kept for an arcade or story game: the story intro's pictures, the menus' songs)
	endingDestroy(frontendTakeIntro());
	audioFreePreloadedMusic();
	consoleClear();
	Characters chars;
	void* attackBlob;
	AttackList attacks;
	if (!loadCharacters(&chars) || !loadAttacks(&attackBlob, &attacks)) {
		printf("\x1b[31mCan't read " TMN_DATA_ROOT "characters.bin or attacks.bin.\x1b[0m\nSTART for menu.\n");
		free(chars.blob);
		waitForStart();
		return false;
	}
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		if (strcmp(kFontNames[i], "NutshellNewsEmboss"))
			fontLoad(&gFonts[i], kFontNames[i]);
	loadButtonGlyphs();
	loadSpeechBubbles();
	const HudEnv hudEnv = { dataSet, sheetSet, fontNamed, preloadAllSheets, false, true };
	Hud* hud = hudCreate(&hudEnv);
	audioInit();
	gPlaySoundHook = playSoundHook;
	gPlayerSetLoader = dataSet;
	gAudioHooks = &kAudioHooks;
	// The hero picked (its animation folder), in its palette
	int character = 0;
	char folder[40];
	snprintf(folder, sizeof(folder), "/%s/", animProject ? animProject : "");
	for (int i = 0; animProject && i < chars.hdr->count; i++)
		if (strstr(chars.chars[i].animSet, folder))
			character = i;
	gSurvChars = &chars;
	gSurvChr = &chars.chars[character];
	gSurvAttacks = &attacks;
	gPlayerPalette = palette > 0 ? palette : DEFAULT_PALETTE;
	gDifficulty = SURV_DIFFICULTY;
	gDisableCameraShake = !frontendShakingEnabled();
	gCharShakingEnabled = frontendShakingEnabled();
	gSurvCarrying = gSurvPlayerAdded = gSurvTracked = false;
	gSurvivalCrystalHook = survCrystalHook;
	gSurvivalSaveHighestLevel = survSaveHighestLevel;
	if (!strcmp(gSurvChr->name, "Casey")) // (Player.LoadPlayerInfo)
		achievementUnlock(ACH_BEWARE_LAWBREAKERS);

	// CharacterSelect.StartSurvival: GameInfo.StartSurvival (the run's first dimension, its wave randomizer seeded from
	// the clock), the story intro the first time this session
	const char* failed = NULL;
	bool loaded = false;
	{
		// (every dimension's level has the dimension list and settings: the first one's read for them)
		void* any = readLevel("level/Survival_Paradox.lvl", NULL);
		const LvlHeader* lh = any;
		if (any && lh->survivalOffset) {
			memset(&gSurvInfo, 0, sizeof(gSurvInfo));
			gSurvCardDimension = -1;
			survivalInfoStart(&gSurvInfo, (const LvlSurvival*)((const uint8_t*)any + lh->survivalOffset),
			                  (int)(osGetTime() & 0x7FFFFFFF), -1, run->skipToLevel);
			loaded = true;
		}
		if (any)
			linearFree(any);
	}
	if (!loaded)
		failed = "level/Survival_Paradox.lvl";
	else if (!gSurvSeenIntro) {
		gSurvSeenIntro = true; // (GameInfo.StartSurvival)
		survCutscene(top, "SurvivalStoryIntro");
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
		gSurvPlayerSet = dataSet(gSurvChr->animSet);
		loaded = gSurvPlayerSet && survLoad(top, hud, true, switchFrame == 1, &failed);
		if (!gSurvPlayerSet)
			failed = gSurvChr->animSet;
	}
	if (loaded) { // (the pause menu's, so pausing loads nothing; in the linear heap)
		dataUseVideoMemory(false);
		PauseInfo info = survPauseInfo();
		pausePreload(fontNamed, &info);
		dataUseVideoMemory(true);
		if (!titleCardBottomShown()) { // (the bottom screen's picture stays)
			consoleClear();
			dataPrintMemoryFree();
		}
		playlogSetContext("Survival");
		playlogNewStage();
		playlogNote("start: survival, %s, dimension %s, level %d", gSurvChr->name,
		            gSurvInfo.dims[gSurvInfo.currentDimension].name, gSurvInfo.level);
		playlogMemoryReport();
		playlogOtherMemory();
		playlogFlush();
		animSetLateLogging(true);
		if (!titleCardBottomShown())
			consoleClear(); // (the bottom screen empty in play, without its picture)
	} else {
		consoleClear();
		printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "survival");
		printf("Graphics memory free: %.1f MB\nSTART to go on.\n", linearSpaceFree() / 1048576.0f);
		playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "survival",
		            linearSpaceFree() / 1048576.0f);
	}

	ScreenView view = { 0 };
	if (loaded)
		viewUpdate(&view, &gCams[0], &gStages[0], NULL, true);
	bool paused = false, closing = false;
	bool survResumePending = false; // (the frame that paused: its scene's PostTick and the rest still to come)
	float quitFade = -1;
	bool quitRun = false; // (the pause menu's Quit Run: the main menu's context starts on its title)
	int leave = -1; // (SURVIVAL_LEAVE_*: where the context's switch went)
	float oldStickX = 0, oldStickY = 0;
	int logWriteIn = 0;
	u64 lastFrameEnd = svcGetSystemTick();
	while (loaded && leave < 0 && !(closing = !aptMainLoop())) {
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
			int r = pauseUpdate(down, &info);
			hudPausedTick(hud, pauseInPausedState(), FRAME_TIME);
			gDisableCameraShake = !frontendShakingEnabled();
			gCharShakingEnabled = frontendShakingEnabled();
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
			} else if (r == PAUSE_QUIT) { // (ConfirmedReturnToMainMenu: the main menu's context, on its title)
				quitFade = 0;
				quitRun = true;
				survivalContextSwitch(&gSurvRun, SURVIVAL_LEAVE_MAIN_MENU, SURV_QUIT_FADE);
			}
			audioTick(FRAME_TIME);
		} else {
			// MainHUD.CanMenuPause (not in the survival fades, not in its game over, the level not completed): START
			// pauses in this frame's HUD tick, after the scene's objects
			bool pauseRequest = (down & KEY_START) && survivalCanPause(&gSurv);
			u64 tickStart = svcGetSystemTick();
			float sx, sy;
			readStick(&sx, &sy);
#ifdef SURVIVAL_TEST
			testBotInput(scene, gSurvPlayerAdded ? &gPlayer : NULL, &held, &down, &sx, &sy);
#endif
			PlayerInput in = inputFrom(held, down, sx, sy, &oldStickX, &oldStickY);
			if (gSurvPlayerAdded)
				playerSetInput(&gPlayer, &in);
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
				// The context's switch (TravelToDimension): the old one's gone (the player's PlayerInfo kept), the
				// next dimension's level and stage loaded, its context's Init, Reset, DoneLoading; ContextManager.Tick
				// goes on with its fade and the new context's tick
				if (gSurvPlayerAdded) {
					gSurvCarry = playerSaveCarry(&gPlayer);
					gSurvCarrying = true;
					gSurvPlayerAdded = false;
				}
				animSetLateLogging(false);
				playlogNote("dimension %s, level %d", gSurvInfo.dims[gSurvInfo.currentDimension].name, gSurvInfo.level);
				playlogFlush();
				consoleClear(); // (the bottom screen: the loading line, as the first dimension's)
				printf("Loading...\n");
				if (!survLoad(top, hud, false, false, &failed)) { // (the switch's last update owed: the card's)
					consoleClear();
					printf("\x1b[31mFailed to load %s.\x1b[0m\n", failed ? failed : "the dimension");
					printf("Graphics memory free: %.1f MB\nSTART to go on.\n", linearSpaceFree() / 1048576.0f);
					playlogNote("failed to load %s: graphics memory free %.1f MB", failed ? failed : "the dimension",
					            linearSpaceFree() / 1048576.0f);
					loaded = false;
					break;
				}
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
				// (the player, a pooled object: out of the scene's list once inactive (the arena's cleanup); its
				// PlayerInfo keeps HP, lives, score for its next spawn)
				if (gSurvPlayerAdded && gPlayer.c.obj.disposed) {
					gSurvCarry = playerSaveCarry(&gPlayer);
					gSurvCarry.keepsPushback = true;
					gSurvCarrying = true;
					gSurvPlayerAdded = false;
					gPlayerIn = false;
				}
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
			if (!noLives && gSurvPlayerAdded && !gSurvInfo.hasDefeatedFinalBoss && gPlayer.lifeCount < 3)
				gPlayer.lifeCount = 9;
#endif
			audioTick(FRAME_TIME);
			viewUpdate(&view, &gCams[0], &gStages[0], gSurvPlayerAdded ? &gPlayer : NULL, false);
			enemyChromeDomeRender(scene);
			playerMutationRender(scene);
			if (fr == SURVIVAL_FRAME_TICK && !scene->frozeThisFrame) { // (MainHUD.Tick: not in a freeze frame)
				hudButtonsPressed(hud, (down & KEY_A) != 0, (down & KEY_X) != 0, (down & KEY_L) != 0);
				hudTick(hud, scene, &gPlayer, &gCams[0], false, FRAME_TIME);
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
		survDraw(top, hud, &view, paused, -1); // (Quit Run's fade: ContextManager's, drawn with it)
		u64 now = svcGetSystemTick();
		float frameMs = (now - lastFrameEnd) / (float)CPU_TICKS_PER_MSEC;
		lastFrameEnd = now;
		playlogFrame(tickMs, C3D_GetProcessingTime(), C3D_GetDrawingTime(), frameMs,
		             paused ? "paused" : quitFade >= 0 ? "quitting" : "play", gPlayer.c.obj.pos.x, gPlayer.c.obj.pos.y);
	}
	animSetLateLogging(false);
	if (paused)
		pauseClose();
	playlogNote("left survival (%d)", leave);
	playlogFlush();
	// The run's results (its score and time, the hero's crystals then and now), before everything of it goes
	SurvivalResults results = { 0 };
	snprintf(results.character, sizeof(results.character), "%s", gSurvChr->name);
	snprintf(results.animProject, sizeof(results.animProject), "%s", animProject ? animProject : "");
	results.palette = gPlayerPalette;
	results.score = gPlayer.score;
	results.time = gSurvInfo.sessionTime;
	results.level = gSurvInfo.level;
	results.success = gSurvInfo.success;
	const uint8_t* now = saveHeroCrystals(saveGet(), gSurvChr->name);
	for (int i = 0; i < SAVE_SURVIVAL_DIMENSIONS; i++) {
		results.crystals[i] = now ? now[i] : 0;
		results.startingCrystals[i] = gSurvTracked ? gSurvStartCrystals[i] : results.crystals[i];
	}
	bool success = gSurvInfo.success;
	survUnload();
	saveAchievements();
	saveWrite();
	for (unsigned i = 0; i < sizeof(gFonts) / sizeof(gFonts[0]); i++)
		fontFree(&gFonts[i]);
	hudDestroy(hud);
	freeButtonGlyphs();
	freeSpeechBubbles();
	if (!loaded && !closing)
		waitForStart();
	gContextLoading = false; // (the screens after it: not this context's)
	// Where the run went: ReturnHome's story ending, or the game over's ending after the final boss, then the results
	// (SurvivalResultsMenu: Try Again, the character select; Abandon, the main menu); the pause menu's Quit Run, the
	// main menu
	if (!closing && (leave == SURVIVAL_LEAVE_RESULTS || leave == SURVIVAL_LEAVE_GAME_OVER_ENDING)) {
		if (leave == SURVIVAL_LEAVE_GAME_OVER_ENDING)
			survCutscene(top, "SurvivalGameOverEnding");
		else if (success)
			survCutscene(top, "SurvivalStoryEnding");
		int r = frontendSurvivalResults(top, &results);
		run->ended = r == 0 ? SURVIVAL_END_TRY_AGAIN : r == 1 ? SURVIVAL_END_MAIN_MENU : SURVIVAL_END_QUIT;
		closing = r < 0;
	} else if (!closing) {
		run->ended = quitRun ? SURVIVAL_END_TITLE : SURVIVAL_END_MAIN_MENU;
	}
	gPlaySoundHook = NULL;
	gAudioHooks = NULL;
	audioStopAll();
	audioExit();
	free(attackBlob);
	free(chars.blob);
	gSurvChars = NULL;
	gSurvChr = NULL;
	dataUseVideoMemory(false);
	consoleClear();
	return !closing;
}
