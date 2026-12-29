// Joining a co-op game as it goes (included in game.c, before gameRun). PC's drop-in (PacketPrepareJoinGame and
// PacketSyncGame) over the port's lockstep: the host, a place free in its game (its other player's left), takes in a
// 3DS that's joined its party. Its game's held while it sends the joining 3DS the whole state (snapshot.h, in pieces:
// netxfer.h); then both add the new player the same way and go on in step from there, the player picking its hero in
// its HUD panel (CharacterSelectionPanel's game mode, from its inputs on both 3DSes) before it's spawned.
//
// The host: partyJoinWanted -> hostTakeJoin: the party's start for the guest (joining, the stage, the lockstep's next
// number); the guest's 3DS loads the stage and says so (JOIN_LOADED); the state's description, then its bytes; the guest
// says it's in (JOIN_READY); the player added (joinAddPlayer), the next lockstep session started.
// The joining 3DS: gameRun with coop->joining loads the stage as usual, then joinerTakeGame: JOIN_LOADED until the
// host's JOIN_INFO, the description (snapApplyBegin), the bytes (snapApplyBytes), snapApplyEnd; the player added; the
// session started, JOIN_READY sent until the host's first inputs come.

#define JOIN_MAGIC 0x4A4E4D54u // "TMNJ"
enum { JOIN_LOADED = 1, JOIN_INFO, JOIN_READY };
// What the joining 3DS's save says of its heroes, for picking one in the game (its JOIN_LOADED's: both 3DSes run its
// panel with it): the ones it can pick (a bit each, the front end's order: CharacterManager.Characters'), each one's
// palettes (a bit a texture row), and its Force classic palette option (SettingsSaveGame.StaticForceClassicPalette: no
// palette picked)
#define JOIN_HEROES PLAYER_PICK_HEROES
typedef struct {
	uint32_t open;
	uint32_t palettes[JOIN_HEROES];
	uint8_t  classicPalette, pad[3];
} JoinHeroes;
static JoinHeroes gPickHeroes[NET_MAX_PLAYERS];
static int        gPickHero[NET_MAX_PLAYERS], gPickPalette[NET_MAX_PLAYERS]; // (CurrentSelection, CurrentPalette)
typedef struct {
	uint32_t magic, id;
	uint8_t  kind, pad[3];
	uint32_t descSize, bytesSize;
	char     music[64];          // (JOIN_INFO: the host's song, "" none; the joining 3DS plays the same...)
	uint8_t  musicIntro, musicLoop, pad2[2];
	float    musicVolume;
	uint32_t musicBlock, musicSample; // (...from the same place: where it is as this is sent, AUDIO_NO_PLACE its start)
	JoinHeroes heroes;           // (JOIN_LOADED: the joining 3DS's)
} JoinMsg;

#define JOIN_START_MS   12000 // (the party's start for the guest: answered by then, or given up)
#define JOIN_LOAD_MS    90000 // (the guest's stage load: an Old 3DS's longest, with room)
#define JOIN_STEP_MS    30000 // (each step after: the transfers, the guest's taking it in)
#define JOIN_PER_FRAME  16    // (transfer pieces a frame: more than the send queue takes, ~12)

// (the stage loop's own, for a player joining: its characters, the HUDs, the completion screen; how it adds a player:
// joinAddPlayer, survival's survJoinAddPlayer)
typedef struct JoinEnv JoinEnv;
struct JoinEnv {
	const Characters* chars;
	int*              characters;
	const AttackList* attacks;
	Hud*              hud;
	Hud**             hudOthers;
	CompletionHUD*    completion;
	// (the hero picked: the player set up with it)
	void              (*addPlayer)(const JoinEnv* e, Scene* scene, int k, int character, int palette,
	                               const PlayerControls* controls);
	// (survival's: its run no longer takes players (SurvivalInfo.IsLocked), and a player picking its hero or not)
	bool              (*closed)(void);
	void              (*setPicking)(int k, bool picking);
};

static uint32_t joinId(const GameCoop* coop, uint32_t session) { return coop->seed ^ (session * 2654435761u) ^ 0x4A4F494Eu; }

static void joinSend(const GameCoop* coop, uint32_t session, int kind, uint32_t descSize, uint32_t bytesSize)
{
	JoinMsg m = { JOIN_MAGIC, joinId(coop, session), (uint8_t)kind, { 0 }, descSize, bytesSize };
	if (kind == JOIN_LOADED)
		m.heroes = gPickHeroes[coop->local];
	if (kind == JOIN_INFO) {
		bool intro, loop;
		audioMusicNow(m.music, sizeof(m.music), &intro, &loop, &m.musicVolume, &m.musicBlock, &m.musicSample);
		m.musicIntro = intro;
		m.musicLoop = loop;
	}
	NetLink l = netlinkLinkFor(JOIN_MAGIC);
	l.send(l.ctx, &m, sizeof(m));
}

// The next message of this join waiting (its kind; 0: none)
static int joinRecv(const GameCoop* coop, uint32_t session, JoinMsg* out)
{
	NetLink l = netlinkLinkFor(JOIN_MAGIC);
	JoinMsg m;
	size_t n;
	while ((n = l.recv(l.ctx, &m, sizeof(m))) > 0)
		if (n == sizeof(m) && m.magic == JOIN_MAGIC && m.id == joinId(coop, session)) {
			*out = m;
			return m.kind;
		}
	return 0;
}

static void xferTakeAll(NetXfer* x)
{
	NetLink l = netlinkLinkFor(NETXFER_MAGIC);
	static uint8_t buf[1500];
	size_t n;
	while ((n = l.recv(l.ctx, buf, sizeof(buf))) > 0)
		netXferTake(x, buf, n, netNowMs());
}

// (the transfers' ends: a buffer's bytes; the state's bytes, read where they are and taken in where they go)
static size_t readBuffer(void* ctx, size_t at, void* out, size_t n)
{
	const SnapBuffer* b = ctx;
	if (at > b->size || n > b->size - at)
		return 0;
	memcpy(out, b->data + at, n);
	return n;
}
static bool writeBuffer(void* ctx, size_t at, const void* data, size_t n)
{
	SnapBuffer* b = ctx;
	if (at > b->size || n > b->size - at)
		return false;
	memcpy(b->data + at, data, n);
	return true;
}
static size_t readState(void* ctx, size_t at, void* out, size_t n) { (void)ctx; return snapCopiedRead(at, out, n); }
static bool writeState(void* ctx, size_t at, const void* data, size_t n) { (void)ctx; return snapApplyBytes(at, data, n); }

// A set the host has and this 3DS doesn't yet (its pools grown, a cutscene's)
static bool joinLoadAsset(void* ctx, const char* key)
{
	(void)ctx;
	return !strncmp(key, "set ", 4) && dataSet(key + 4) != NULL;
}

// The line on the bottom screen while a join goes on (as coopWaitLine's: the picture under it kept, put back after)
static void joinLine(bool show, const char* text)
{
	static u16 under[GSP_SCREEN_HEIGHT_BOTTOM][WAIT_LINE_H];
	u16 fbW, fbH;
	u16* fb = (u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &fbW, &fbH);
	if (!fb || fbH != GSP_SCREEN_HEIGHT_BOTTOM || gfxGetScreenFormat(GFX_BOTTOM) != GSP_RGB565_OES)
		return;
	for (int x = 0; x < fbH; x++) {
		if (show)
			memcpy(under[x], fb + x * fbW, sizeof(under[x]));
		else
			memcpy(fb + x * fbW, under[x], sizeof(under[x]));
	}
	if (show) // (40 columns at most)
		printf("\x1b[29;1H%.40s\x1b[K\x1b[30;1H\x1b[K\x1b[1;1H", text);
	else
		GSPGPU_FlushDataCache(fb, (u32)fbW * fbH * 2);
}

// A character's sound bank (its folder's), loaded if it isn't
static void joinLoadCharacterBank(const char* animSet)
{
	const char* p = strstr(animSet, "Players/");
	if (!p)
		return;
	char folder[64];
	p += 8;
	snprintf(folder, sizeof(folder), "%.*s", (int)strcspn(p, "/"), p);
	if (!audioBankLoaded(folder))
		audioLoadBank(folder);
}

// A player's character and palette in the co-op game's settings (its animation folder: anim/Players/<it>/), for the next
// stages' loads (gameRun's characters, palettes)
static void joinSetCoopCharacter(GameCoop* c, int k, const char* animSet, int palette)
{
	const char* p = animSet ? strstr(animSet, "Players/") : NULL;
	if (p) {
		p += 8;
		snprintf(c->animProject[k], sizeof(c->animProject[k]), "%.*s", (int)strcspn(p, "/"), p);
	}
	c->palette[k] = palette;
}

// The hero this 3DS's player picked in the game (on the world map, or in its HUD panel joining or continuing) its party
// member's too: the game's PlayerInfo.SelectedCharacter, which everything reads (the party's state to the other 3DS,
// the party's character select when it goes back to it). The co-op game's (joinSetCoopCharacter) alone left the party
// on the hero it started with.
static void joinOwnHeroPicked(int k)
{
	if (!gCoop || k != gCoop->local || partyState() != PARTY_ONLINE)
		return;
	PlayerControls own;
	frontendOwnControls(&own);
	partySetOwn(gPickHero[k], gPickHero[k], gPickPalette[k], true, &own);
}

// The character a joining player takes the place of (the player whose 3DS left the game), when it's another: its sheets
// and sound bank freed (an Old 3DS hasn't the memory for a third character's), unless another player's is the same. Its
// data stays (the player's state points into it, the snapshot too); what of it's drawn again is loaded again.
static void joinFreeOldCharacter(int k, const TchrCharacter* next)
{
	const Player* p = &gPlayers[k];
	const TchrCharacter* old = p->chr;
	if (!old || !strcmp(old->animSet, next->animSet))
		return;
	for (int j = 0; j < gPlayerCount; j++)
		if (j != k && gPlayers[j].chr && !strcmp(gPlayers[j].chr->animSet, old->animSet))
			return;
	const AnimSet* sets[4] = { p->c.anim.set, p->underlay.set, p->vfxLayer.set, p->c.hasEquip ? p->c.equip.set : NULL };
	int freed = 0;
	for (int i = 0; i < 4; i++) {
		bool shared = !sets[i];
		for (int j = 0; j < i && !shared; j++)
			shared = sets[j] == sets[i];
		for (int j = 0; j < gPlayerCount && !shared; j++) // (another player's own: kept)
			shared = j != k && (gPlayers[j].c.anim.set == sets[i] || gPlayers[j].underlay.set == sets[i] ||
			                    gPlayers[j].vfxLayer.set == sets[i] || gPlayers[j].c.equip.set == sets[i]);
		if (!shared)
			freed += freeSetSheets(sets[i]);
	}
	const char* f = strstr(old->animSet, "Players/");
	if (f) {
		char folder[64];
		f += 8;
		snprintf(folder, sizeof(folder), "%.*s", (int)strcspn(f, "/"), f);
		if (audioBankLoaded(folder)) {
			audioFreeBank(folder);
			freed++;
		}
	}
	if (freed) // (this 3DS had it: the host, its player's character before)
		playlogNote("join: %s's sheets and sounds freed for %s (%.1f MB graphics memory free)", old->name, next->name,
		            linearSpaceFree() / 1048576.0f);
}

// The chars index of a front end hero (its animation folder's character)
static int joinCharacterOf(const Characters* chars, int hero)
{
	char folder[40];
	snprintf(folder, sizeof(folder), "/%s/", frontendHeroAnimProject(hero));
	for (int i = 0; i < chars->hdr->count; i++)
		if (strstr(chars->chars[i].animSet, folder))
			return i;
	return 0;
}

// (a hero's load in the middle of play: the music's stream fed between its files, the frame held that long)
static void joinMusicFeed(void) { audioMusicTick(0); }

// The hero picked (ConfirmCharacter), the same on both 3DSes: the player set up with it (its character, palette and
// options; GamePlayerInfo.StartGame's stats), out of the scene until the spawner brings it in (SpawnIn, dropping in), its
// HUD panel waiting for that (StateWaitForPlayerSpawn), the level complete screen's portraits for it.
static void joinAddPlayer(const JoinEnv* e, Scene* scene, int k, int character, int palette, const PlayerControls* controls)
{
	GameCoop* coop = gCoop;
	u64 t0 = svcGetSystemTick();
	gDataReadHook = joinMusicFeed;
	const TchrCharacter* kc = &e->chars->chars[character];
	joinFreeOldCharacter(k, kc);
	e->characters[k] = character;
	gPlayerPalettes[k] = palette > 0 ? palette : DEFAULT_PALETTE;
	coop->controls[k] = *controls;
	joinSetCoopCharacter(coop, k, kc->animSet, palette); // (the next stage's player k too)
	joinOwnHeroPicked(k);
	if (k == 1)
		gSecondPlayerSet = kc->animSet; // (its sounds: the stage's banks with P2's)
	joinMusicFeed();
	joinLoadCharacterBank(kc->animSet);
	const AnimSet* set = dataSet(kc->animSet);
	Player* p = &gPlayers[k];
	// (ConfirmCharacter: a joining player's StartGame, a continue's StartLevel: the stats from none, the score a continue's
	// player has kept (GamePlayerInfo.Score: 0 since UseContinue, or given back by a spawn meanwhile))
	int keptScore = gContPicking[k] ? p->score : 0;
	playerInit(p, kc, &e->chars->hdr->settings, set, e->attacks, scene, NULL, NULL);
	p->playerId = k;
	p->score = keptScore;
	gContPicking[k] = false;
	p->controls = &coop->controls[k];
	if (!strcmp(kc->name, "Casey") && k == coop->local) // (Player.LoadPlayerInfo: this 3DS's player's)
		achievementUnlock(ACH_BEWARE_LAWBREAKERS);
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, kc->name);
	if (cls)
		playerSetClass(p, cls);
	if (gStory) { // (story mode: its save's, the hero's power level and score; the save the other 3DS's copy of it here)
		gStorySaves[k] = coop->saves[k] ? coop->saves[k] : saveGet();
		SaveHero* h = saveHero(gStorySaves[k], kc->name);
		playerSetStoryProgress(p, h ? h->powerLevel : 0, h ? h->score : 0);
		gStoryHeroes[k] = h;
	}
	sceneTakeBackLast(scene); // (playerInit put it in the scene's list: out until it's spawned)
	gPlayersIn[k] = false;
	gInSession[k] = true;
	coop->picking &= ~(1u << k);
	for (int r = 0; r < gRoomsLoaded; r++)
		setSessionPlayers(&gScenes[r]);
	scene->spawnPlayer = gameSpawnPlayer;
	preloadPlayer(&gLevel, scene, p, set, true);
	Hud* h = k ? e->hudOthers[k] : e->hud;
	hudPanelRejoin(h);
	if (k)
		hudPanelStart(h, p);
	const char* shortName = cls ? cls->p.infoShortName : kc->name;
	int hero = frontendHeroOfAnimSet(kc->animSet);
	hudPanelPick(h, hero >= 0 ? frontendHeroInternalName(hero) : kc->name, shortName, gPlayerPalettes[k], false, true);
	LevelCompleteInfo players;
	completionPlayers(&players, sceneSessionPlayers(scene));
	completionCoopStart(e->completion, &players);
	gDataReadHook = NULL;
	joinMusicFeed();
	playlogNote("join: player %d picked %s (palette %d), frame %u of session %u, set up in %.0f ms", k + 1, kc->name,
	            palette, (unsigned)gNet.frame, (unsigned)gNetSession,
	            (svcGetSystemTick() - t0) / (float)CPU_TICKS_PER_MSEC);
}

// ---- The joining player's hero, picked in the game (CharacterSelectionPanel's game mode) ----

// The front end hero of an animation folder (anim/Players/<it>/; -1: none)
static int pickHeroOfProject(const char* project)
{
	char set[48];
	snprintf(set, sizeof(set), "Players/%s/", project);
	return frontendHeroOfAnimSet(set);
}

// The front end hero another player has (CharacterManager.GetPlayerIDForCharacter: someone in PlayerManager's players
// with it picked: the game's players still in it, their heroes as the co-op game has them, in a stage or on the map)
static bool pickTaken(const GameCoop* c, int k, int hero)
{
	for (int j = 0; c && j < c->players && j < NET_MAX_PLAYERS; j++)
		if (j != k && !(c->left >> j & 1) && !(c->picking >> j & 1) && pickHeroOfProject(c->animProject[j]) == hero)
			return true;
	return false;
}

// CharacterManager.GetNextAvailableCharacterIndex (dir 1) / GetPreviousAvailableCharacterIndex (-1): from the one after
// (before) start, the first the player's save has open and no other player has; 0 for none
static int pickAvailable(const GameCoop* c, int k, int start, int dir)
{
	int n = frontendHeroCount();
	if (n > JOIN_HEROES)
		n = JOIN_HEROES;
	if (n <= 0)
		return 0;
	int num = dir > 0 ? (start + 1) % n : start - 1 < 0 ? n - 1 : start - 1, first = num;
	do {
		if ((gPickHeroes[k].open >> num & 1) && !pickTaken(c, k, num))
			return num;
		num = dir > 0 ? (num + 1) % n : num - 1 < 0 ? n - 1 : num - 1;
	} while (num != first);
	return 0;
}

// The hero's panel set's palette rows (the HUD's, anim/HUD/PlayerHUD/<it>/, and the world map's, as many: kept from the
// join's load of the HUD's, for the map)
static int gPickRows[JOIN_HEROES];
static int pickRows(int hero)
{
	if (hero < 0 || hero >= JOIN_HEROES)
		return 0;
	if (!gPickRows[hero]) {
		char path[96];
		const char* n = frontendHeroInternalName(hero);
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", n, n);
		const AnimSet* set = dataSet(path);
		gPickRows[hero] = set ? set->hdr->paletteRows + 1 : 1; // (+1: known)
	}
	return gPickRows[hero] - 1;
}

// CharacterInfo.ApplyNextValidPalette (dir 1) / ApplyPrevValidPalette (-1) on the panel's texture row: the next one the
// player's save has open (row 0 always; past the last: the first)
static int pickNextPalette(int k, int hero, int id, int dir)
{
	int rows = pickRows(hero), min = rows > 0 ? 1 : 0, max = rows > 0 ? rows - 1 : 0;
	uint32_t open = hero >= 0 && hero < JOIN_HEROES ? gPickHeroes[k].palettes[hero] : 1;
	for (int guard = 0; guard < 64; guard++) {
		if (dir > 0) {
			id = id + 1 > max ? 0 : id + 1; // (out of range: 0)
			if (id == 0)
				return min;
		} else {
			id = id > min ? id - 1 : max;
			if (id == min)
				return id;
		}
		if (id == 0 || (id < 32 && (open >> id & 1)))
			return id;
	}
	return id;
}

// UpdateCharacterSelection: the panel for the hero it's on (this 3DS's palette option drawing it)
static void pickShow(const JoinEnv* e, int k)
{
	int hero = gPickHero[k];
	const char* internal = frontendHeroInternalName(hero);
	int character = joinCharacterOf(e->chars, hero);
	const LvlPlayerClass* cls = levelPlayerClass(&gLevel, e->chars->chars[character].name);
	Hud* h = k ? e->hudOthers[k] : e->hud;
	hudPanelPick(h, internal, cls ? cls->p.infoShortName : internal, gForceClassicPalette ? 1 : gPickPalette[k],
	             !gForceClassicPalette, false);
}

// Every hero's HUD panel loaded now (with the stage's sets): no SD card read as the player goes through them
static void pickPreloadPanels(void)
{
	for (int i = 0; i < frontendHeroCount(); i++) {
		char path[96];
		const char* n = frontendHeroInternalName(i);
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", n, n);
		const AnimSet* set = dataSet(path);
		if (set)
			preloadAllSheets(set, DEFAULT_PALETTE);
		pickRows(i);
	}
}

// This 3DS's own heroes, for its JOIN_LOADED (and its own panel): what its save has open
static void joinOwnHeroes(int local)
{
	JoinHeroes* o = &gPickHeroes[local];
	memset(o, 0, sizeof(*o));
	o->open = frontendHeroesOpen();
	for (int i = 0; i < JOIN_HEROES && i < frontendHeroCount(); i++)
		o->palettes[i] = frontendHeroPalettesOpen(i);
	o->classicPalette = gForceClassicPalette;
}

// PlayerManager.AddPlayer for a player joining the game as it goes, the same on both 3DSes (the host's game held where the
// joining 3DS's copy of it is): in PlayerManager's players for every room (what scales with them counts it), its hero not
// picked yet (SelectedCharacter 255: out of the scene, the spawner leaving it be), its options, its HUD panel picking
// (StateSelectCharacter, from the first hero after its place its save has: GetNextAvailableCharacterIndex(index - 1)); the
// sounds' state alike from here.
static void joinAddPicker(const JoinEnv* e, Scene* scene, int k, const PlayerControls* controls)
{
	GameCoop* coop = gCoop;
	coop->controls[k] = *controls;
	coop->left &= ~(1u << k);
	coop->picking |= 1u << k;
	gContState[k] = CONT_NONE; // (a new panel's: nothing of the player that left)
	gContPicking[k] = false;
	gContScore[k] = 0;
	netplayRejoin(&gNet, k);
	gPlayersIn[k] = false;
	gInSession[k] = true;
	for (int r = 0; r < gRoomsLoaded; r++)
		setSessionPlayers(&gScenes[r]);
	scene->spawnPlayer = gameSpawnPlayer;
	if (gStory) {
		gStorySaves[k] = coop->saves[k] ? coop->saves[k] : saveGet();
		gStoryHeroes[k] = NULL;
	}
	if (e->setPicking)
		e->setPicking(k, true);
	pickPreloadPanels();
	gPickHero[k] = pickAvailable(coop, k, k - 1, 1);
	gPickPalette[k] = DEFAULT_PALETTE; // (SelectedPalette 1)
	Hud* h = k ? e->hudOthers[k] : e->hud;
	hudPanelRejoin(h);
	if (k)
		hudPanelStart(h, NULL);
	pickShow(e, k);
	audioJoinReset();
	playlogNote("join: player %d in, picking its hero (on %s; heroes open %08lx), frame %u of session %u", k + 1,
	            frontendHeroInternalName(gPickHero[k]), (unsigned long)gPickHeroes[k].open, (unsigned)gNet.frame,
	            (unsigned)gNetSession);
}

// A stage's start with a player still picking its hero (CharacterSelectionPanel.Reset: SelectedCharacter 255, its
// StateSelectCharacter again): out of the scene, its panel picking where it was
static void joinPickResume(const JoinEnv* e, Scene* scene, int k)
{
	gPlayersIn[k] = false;
	scene->spawnPlayer = gameSpawnPlayer;
	if (e->setPicking)
		e->setPicking(k, true);
	pickPreloadPanels();
	// (the new panel's StateSelectCharacter from none: the first hero after its place its save has, SelectedPalette 1)
	gPickHero[k] = pickAvailable(gCoop, k, k - 1, 1);
	gPickPalette[k] = DEFAULT_PALETTE;
	pickShow(e, k);
}

// The players picking their heroes: CharacterSelectionPanel.StateSelectCharacter's tick (the game's mode), from each one's
// lockstep input on every 3DS alike (MainHUD.Tick's: not paused, not in a freeze frame). Left and right: the hero (the next
// one its save has open and no other player has; its first palette row), down and up: its palette (unless its 3DS forces
// the classic one), A: picked (ConfirmCharacter, unless another player has it): the player set up with it, the spawner to
// bring it in. The move sound heard on its own 3DS only (played alike on both: the sounds' state the same). Survival, its
// run closed to joining meanwhile (SurvivalInfo.IsLocked): the player's out of it (PlayerManager.RemovePlayer): -1.
// StateSelectCharacter's input (the game's mode and the world map's): left and right the hero, down and up its palette
// (unless the player's 3DS forces the classic one), the move sound heard on its own 3DS only (played alike on both: the
// sounds' state the same). 1 moved, 2 A (ConfirmCharacter: unless another player has the hero), 0 neither.
static int pickInput(const GameCoop* c, int k, u32 down)
{
	int hero = gPickHero[k];
	bool moved = false;
	if (down & KEY_LEFT) {
		gPickHero[k] = pickAvailable(c, k, hero, -1);
		gPickPalette[k] = pickRows(gPickHero[k]) > 0 ? 1 : 0; // (AnimationTextureIDMin)
		moved = true;
	} else if (down & KEY_RIGHT) {
		gPickHero[k] = pickAvailable(c, k, hero, 1);
		gPickPalette[k] = pickRows(gPickHero[k]) > 0 ? 1 : 0;
		moved = true;
	} else if (!gPickHeroes[k].classicPalette && (down & KEY_DOWN)) {
		gPickPalette[k] = pickNextPalette(k, hero, gPickPalette[k], 1);
		moved = true;
	} else if (!gPickHeroes[k].classicPalette && (down & KEY_UP)) {
		gPickPalette[k] = pickNextPalette(k, hero, gPickPalette[k], -1);
		moved = true;
	}
	if (moved) {
		audioPlayHeard("Menus\\CharacterSelection_Move", k == c->local);
		return 1;
	}
	return (down & KEY_A) && !pickTaken(c, k, hero) ? 2 : 0;
}

// The picked hero's palette row as this 3DS draws it (its own Force classic palette option)
static int pickDrawPalette(int k) { return gForceClassicPalette ? DEFAULT_PALETTE : gPickPalette[k]; }

static int joinPickTick(const JoinEnv* e, Scene* scene, int k, u32 down)
{
	if (!picking(k))
		return 0;
	if (e->closed && e->closed())
		return -1;
	int r = pickInput(gCoop, k, down);
	if (r == 1)
		pickShow(e, k);
	if (r != 2)
		return 0;
	int hero = gPickHero[k];
	int palette = pickDrawPalette(k);
	e->addPlayer(e, scene, k, joinCharacterOf(e->chars, hero), palette, &gCoop->controls[k]);
	gCoop->selectedPalette[k] = (uint8_t)gPickPalette[k];
	if (e->setPicking)
		e->setPicking(k, false);
	return 1;
}

// ---- The world map (a co-op story's, in step): a player still picking its hero picks it there (its map panel's
// CharacterSelectionPanel, WorldMap mode), the same on both 3DSes; nothing loaded, the hero the next stage's ----

int gameMapPicking(const GameCoop* coop) { return coop ? (int)coop->picking : 0; }

bool gameMapUnpick(GameCoop* coop, int k)
{
	// (CharacterSelectionContainer.CancelCharacter: not the host's own player)
	if (!coop || k <= 0 || k >= NET_MAX_PLAYERS || k >= coop->players || (coop->picking >> k & 1) || (coop->left >> k & 1))
		return false;
	int hero = pickHeroOfProject(coop->animProject[k]);
	const SaveGame* s = k == coop->local ? saveGet() : coop->saves[k];
	if (hero < 0 || !s)
		return false;
	// (what its save has open, as both 3DSes have it: its own here, the party's copy there; its 3DS's palette option)
	JoinHeroes* o = &gPickHeroes[k];
	memset(o, 0, sizeof(*o));
	o->open = frontendHeroesOpenIn(s);
	for (int i = 0; i < JOIN_HEROES && i < frontendHeroCount(); i++)
		o->palettes[i] = frontendHeroPalettesOpenIn(s, i);
	o->classicPalette = coop->controls[k].classicPalette;
	gPickHero[k] = hero; // (StateSelectCharacter from StateReady: its CurrentSelection and palette kept)
	gPickPalette[k] = coop->selectedPalette[k] > 0 ? coop->selectedPalette[k] : DEFAULT_PALETTE;
	coop->picking |= 1u << k;
	playlogNote("join: player %d dropped %s on the world map, picking again", k + 1, frontendHeroInternalName(hero));
	return true;
}

void gameMapPickNow(int k, int* hero, int* palette)
{
	*hero = gPickHero[k];
	*palette = pickDrawPalette(k);
}

int gameMapPickTick(GameCoop* coop, int k, u32 down)
{
	if (!coop || k < 0 || k >= NET_MAX_PLAYERS || !(coop->picking >> k & 1))
		return 0;
	int r = pickInput(coop, k, down);
	if (r != 2)
		return r;
	// (ConfirmCharacter, SetCharacter: the player's hero from here, the next stage's; ready, StateReady)
	char set[64];
	snprintf(set, sizeof(set), "anim/Players/%s/", frontendHeroAnimProject(gPickHero[k]));
	joinSetCoopCharacter(coop, k, set, pickDrawPalette(k));
	coop->selectedPalette[k] = (uint8_t)gPickPalette[k];
	joinOwnHeroPicked(k);
	coop->picking &= ~(1u << k);
	playlogNote("join: player %d picked %s (palette %d) on the world map", k + 1, frontendHeroInternalName(gPickHero[k]),
	            gPickPalette[k]);
	return 2;
}

// The snapshot's (gameSnapStatics'): the players' picks (a joining 3DS takes a pick going on as the host has it)
static void joinSnapStatics(void)
{
	SNAP_STATIC(gPickHero, int);
	SNAP_STATIC(gPickPalette, int);
	SNAP_STATIC(gPickHeroes, int32_t); // (no pointers: its words)
}

// The lockstep from here: its next session, every player in it waited for from its first frame
static void joinStartSession(GameCoop* coop, uint32_t session)
{
	gNetSession = session;
	netplayStart(&gNet, &coop->link, gNetSession, coop->local, coop->players, netNowMs());
	gNetDown = 0;
	gNetWaiting = 0;
	gPausedBy = 0;
}

// Whether the host's game can take a joining player now: nothing between (a cutscene, a room's change, the stage's end or
// the game over, the debug menu). Its pause menu's closed for it (the game goes on in step with the new player, unpaused
// on both 3DSes).
static bool joinSafe(const Scene* scene, bool menuOpen, int hudState)
{
	return !menuOpen && hudState == 0 && !gCalledGameOver && !gContextSwitching && gContextSkips == 0 &&
	       !scene->hudCutsceneActive && !scene->cameraInCutscene && gStageRooms.nextRoom < 0 && !gStageRooms.roomExit &&
	       !scene->levelCompletionRequested;
}

// A solo game opened to joining from the pause menu's dash (its party made in it), a player joining it now: the co-op
// game it becomes, its second player not in it until the join adds them (as a co-op game's whose other player's left).
// The game's from here as a party's: its inputs through the lockstep, its next stages' generator from the new seed.
static GameCoop gOpenCoop;
static GameCoop* joinOpenCoop(Hud* hud, Hud** hudOthers, const HudEnv* hudEnv, Scene* scene)
{
	GameCoop* c = &gOpenCoop;
	memset(c, 0, sizeof(*c));
	c->players = 2;
	c->local = 0;
	c->stage = scene->stageNumber;
	c->difficulty = gDifficulty;
	c->disableShake = gDisableCameraShake;
	c->seed = ((uint32_t)svcGetSystemTick() ^ (uint32_t)osGetTime()) | 1;
	c->link = netlinkLinkFor(NET_MAGIC);
	joinSetCoopCharacter(c, 0, gPlayers[0].chr ? gPlayers[0].chr->animSet : NULL, gPlayerPalettes[0]);
	frontendOwnControls(&c->controls[0]); // (its options, its save's heroes: the pause menu's front end data has them)
	c->selectedPalette[0] = (uint8_t)gPlayerPalettes[0];
	coopGameStart(c);
	c->left = 1u << 1;
	c->ended = COOP_END_QUIT;
	gCoop = c;
	gPlayerCount = 2;
	memset(&gPlayers[1], 0, sizeof(gPlayers[1])); // (nothing left from an earlier game: the state's copied as it is)
	gInSession[1] = false;
	gPlayersIn[1] = false;
	gPlayers[0].controls = &c->controls[0]; // (P1's options: the copy every 3DS has)
	snapAsset("coop controls", c->controls, sizeof(c->controls));
	for (int r = 0; r < gRoomsLoaded; r++)
		setSessionPlayers(&gScenes[r]);
	if (!hudOthers[1])
		hudOthers[1] = hudCreate(hudEnv);
	hudPanelLeave(hudOthers[1]);
	hudCoopStart(hud);
	gNetSession++;
	netplayStart(&gNet, &c->link, gNetSession, 0, 2, netNowMs());
	netplayDrop(&gNet, 1, 0);
	gNetDown = 0;
	gNetWaiting = 0;
	gPausedBy = 0;
	memset(gNetOldX, 0, sizeof(gNetOldX));
	memset(gNetOldY, 0, sizeof(gNetOldY));
	playlogNote("join: the solo game opened (seed %08lx)", (unsigned long)c->seed);
	return c;
}

// The host: the guest that's ready (partyJoinWanted) taken into player k's place, its hero to be picked in the game. The
// game's held meanwhile (the screens as they were, a line on the bottom one). True once it's in; false if it wasn't (the
// game goes on alone).
static bool hostTakeJoin(const JoinEnv* e, GameCoop* coop, Scene* scene, int stage, int k, const PartyMember* guest,
                         const PlayerControls* controls)
{
	uint32_t session = gNetSession + 1;
	int heroes[PARTY_MAX], palettes[PARTY_MAX];
	PlayerControls ctl[PARTY_MAX];
	for (int i = 0; i < PARTY_MAX; i++) {
		const PartyMember* m = partyMember(i);
		heroes[i] = m->selected >= 0 ? m->selected : 0;
		palettes[i] = m->palette;
		ctl[i] = coop->controls[i];
	}
	heroes[k] = heroes[0]; // (no hero yet: the joining 3DS loads the stage with the host's player's, nothing more to load)
	palettes[k] = DEFAULT_PALETTE;
	ctl[k] = *controls;
	partyStartJoin(stage, session, coop->mapVisits, coop->seed, coop->disableShake, heroes, palettes, ctl);
	char line[48];
	snprintf(line, sizeof(line), "Waiting for %.20s to join...", guest->name[0] ? guest->name : "a player");
	joinLine(true, line);
	audioStopAll(); // (the game's sounds out while it's held, its music going on; both 3DSes' sounds start over after)
	playlogNote("join: %s joining, stage %d, session %u", guest->name, stage, (unsigned)session);
	playlogFlush();
	SnapBuffer desc = { 0 };
	NetXfer x = { 0 };
	int phase = 0; // 0 the party's start, 1 the guest's load, 2 the description, 3 the state, 4 the guest taking it in
	uint32_t t0 = netNowMs(), phaseMs = t0, infoMs = 0, describeMs = 0;
	bool ok = false;
	const char* why = "the app closing";
	while (aptMainLoop()) {
		uint32_t now = netNowMs();
		if (phase == 0) {
			partyInGame(true);
			if (partyJoinAnswered()) {
				phase = 1;
				phaseMs = now;
			} else if (now - t0 >= JOIN_START_MS || !partyMember(k)->here) {
				why = "the start wasn't answered";
				break;
			} else if (!partyStarting()) { // (said again: the last one's time's up)
				partyStartJoin(stage, session, coop->mapVisits, coop->seed, coop->disableShake, heroes, palettes, ctl);
			}
		}
		JoinMsg m;
		int kind;
		while ((kind = joinRecv(coop, session, &m)) != 0) {
			if (kind == JOIN_LOADED)
				gPickHeroes[k] = m.heroes; // (its save's heroes: its panel's, here as there)
			if (kind == JOIN_LOADED && phase == 1) {
				uint64_t t = svcGetSystemTick();
				NetLink xl = netlinkLinkFor(NETXFER_MAGIC);
				if (!snapDescribe(&desc) || !netXferStartSend(&x, &xl, joinId(coop, session) * 2, desc.size, readBuffer, &desc)) {
					why = "out of memory";
					phase = -1;
					break;
				}
				describeMs = (uint32_t)((svcGetSystemTick() - t) / CPU_TICKS_PER_MSEC);
				if (snapRegistrationError())
					playlogNote("join: %s", snapRegistrationError());
				phase = 2;
				phaseMs = now;
			} else if (kind == JOIN_READY && phase == 4) {
				ok = true;
			}
		}
		if (ok || phase < 0)
			break;
		if (phase == 2 || phase == 3) {
			xferTakeAll(&x);
			if (now - infoMs >= 100) { // (the sizes, now and then: the guest starts its transfers on them)
				joinSend(coop, session, JOIN_INFO, (uint32_t)desc.size, (uint32_t)snapCopiedSize());
				infoMs = now;
			}
			netXferPump(&x, now, JOIN_PER_FRAME);
			if (x.failed) {
				why = "the transfer failed";
				break;
			}
			if (netXferDone(&x)) {
				playlogNote("join: %s sent in %u ms (%u pieces, %u again)", phase == 2 ? "the description" : "the state",
				            (unsigned)(now - phaseMs), (unsigned)x.sent, (unsigned)x.resent);
				netXferFree(&x);
				if (phase == 2) {
					NetLink xl = netlinkLinkFor(NETXFER_MAGIC);
					netXferStartSend(&x, &xl, joinId(coop, session) * 2 + 1, snapCopiedSize(), readState, NULL);
				}
				phase++;
				phaseMs = now;
			}
		}
		if (phase > 0 && netlinkOthers() <= 0) {
			why = "the other 3DS left";
			break;
		}
		if (phase > 0 && now - phaseMs > (phase == 1 ? JOIN_LOAD_MS : JOIN_STEP_MS)) {
			why = phase == 1 ? "its stage didn't load" : "too long";
			break;
		}
		audioMusicTick(FRAME_TIME);
		gspWaitForVBlank();
	}
	joinLine(false, NULL);
	netXferFree(&x);
	size_t descSize = desc.size;
	snapBufferFree(&desc);
	if (!ok) {
		playlogNote("join: given up (%s)", why);
		playlogFlush();
		partyGuestGone();
		return false;
	}
	playlogNote("join: in after %u ms (description %u bytes, made in %u ms; state %u bytes)", (unsigned)(netNowMs() - t0),
	            (unsigned)descSize, (unsigned)describeMs, (unsigned)snapCopiedSize());
	if (partyMode() != PARTY_ARCADE) { // (story, survival: the guest's save, the copy the party brought, this 3DS's for its
		static SaveGame guestSave;    // player from here: its heroes' power levels, crystals)
		size_t n = 0;
		const void* o = partyOtherSave(&n);
		if (o && n == sizeof(guestSave)) {
			memcpy(&guestSave, o, n);
			coop->saves[k] = &guestSave;
		}
	}
	joinAddPicker(e, scene, k, controls);
	joinStartSession(coop, session);
	playlogFlush();
	return true;
}

// The joining 3DS, its stage loaded: the host's state in place of its own (then its loop's own part, its player added
// and the lockstep started: joinerFinish)
static bool joinerReceiveState(GameCoop* coop)
{
	uint32_t session = coop->joinSession;
	joinLine(true, "Joining...");
	joinOwnHeroes(coop->local); // (what its JOIN_LOADED says: its save's heroes, for its panel on both 3DSes)
	SnapBuffer desc = { 0 };
	NetXfer x = { 0 };
	int phase = 0; // 0 waiting for the sizes, 1 the description, 2 the state
	uint32_t t0 = netNowMs(), phaseMs = t0, sentMs = 0, bytesSize = 0;
	bool ok = false, applying = false;
	const char* why = "the app closing";
	static JoinMsg info; // (the host's sizes; its music, the latest said, heard at infoAt)
	uint64_t infoAt = 0;
	void* ownLevel = gLevel.blob; // (this 3DS's level file: gLevel's, a static the copy overwrites)
	while (aptMainLoop()) {
		uint32_t now = netNowMs();
		JoinMsg m;
		int kind;
		while ((kind = joinRecv(coop, session, &m)) != 0) {
			if (kind == JOIN_INFO && phase > 0) { // (the host's music, where it's got to)
				memcpy(info.music, m.music, sizeof(info.music));
				info.music[sizeof(info.music) - 1] = 0;
				info.musicIntro = m.musicIntro;
				info.musicLoop = m.musicLoop;
				info.musicVolume = m.musicVolume;
				info.musicBlock = m.musicBlock;
				info.musicSample = m.musicSample;
				infoAt = osGetTime();
			}
			if (kind == JOIN_INFO && phase == 0) {
				info = m;
				info.music[sizeof(info.music) - 1] = 0;
				infoAt = osGetTime();
				desc.data = malloc(m.descSize ? m.descSize : 1);
				desc.size = desc.cap = m.descSize;
				bytesSize = m.bytesSize;
				NetLink xl = netlinkLinkFor(NETXFER_MAGIC);
				if (!desc.data || !netXferStartRecv(&x, &xl, joinId(coop, session) * 2, desc.size, writeBuffer, &desc)) {
					why = "out of memory";
					goto done;
				}
				phase = 1;
				phaseMs = now;
			}
		}
		if (phase == 0 && now - sentMs >= 150) { // (loaded: said till the host's sizes come)
			joinSend(coop, session, JOIN_LOADED, 0, 0);
			sentMs = now;
		}
		if (phase > 0) {
			xferTakeAll(&x);
			netXferPump(&x, now, 0);
			if (x.failed) {
				why = snapError() ? snapError() : "the transfer failed";
				break;
			}
			if (netXferDone(&x)) {
				// (the host's to hear it's all in: the list a few more times)
				for (int i = 0; i < 4; i++) {
					x.lastAckMs = 0;
					netXferPump(&x, now, 0);
				}
				netXferFree(&x);
				if (phase == 1) {
					applying = true; // (from here this 3DS's own state's going)
					if (!snapApplyBegin(desc.data, desc.size, joinLoadAsset, NULL)) {
						why = snapError();
						break;
					}
					NetLink xl = netlinkLinkFor(NETXFER_MAGIC);
					if (!netXferStartRecv(&x, &xl, joinId(coop, session) * 2 + 1, bytesSize, writeState, NULL)) {
						why = "out of memory";
						break;
					}
					phase = 2;
					phaseMs = now;
				} else {
					ok = snapApplyEnd();
					if (!ok)
						why = snapError();
					break;
				}
			}
		}
		if (netlinkOthers() < 0) {
			why = "the host's gone";
			break;
		}
		if (now - phaseMs > (phase == 0 ? JOIN_STEP_MS : JOIN_STEP_MS)) {
			why = "too long";
			break;
		}
		audioMusicTick(FRAME_TIME);
		gspWaitForVBlank();
	}
done:
	joinLine(false, NULL);
	netXferFree(&x);
	snapBufferFree(&desc);
	if (!ok) {
		playlogNote("join: failed (%s)", why ? why : "?");
		if (applying) { // (the state half this 3DS's, half the host's: none, its stage left as one with nothing in it)
			snapApplyAbort();
			sceneSnapCachesClear();
			gLevel.blob = ownLevel; // (freed with the stage's end)
			gSurvival = NULL;
			playlogNote("join: the copy given up, the stage emptied");
		}
		playlogFlush();
		return false;
	}
	SnapStats ss = snapStats();
	playlogNote("join: the host's state in after %u ms (%d pointers fixed, %d moved)", (unsigned)(netNowMs() - t0),
	            ss.pointersFixed, ss.pointersMoved);
	sceneSnapRestored();
	// (the host's song, not the one this 3DS's load started: the same one going on if it is)
	playlogNote("join: the host's music %s at block %d sample %u, heard %u ms ago (this 3DS's %s)",
	            info.music[0] ? info.music : "none", info.musicBlock == AUDIO_NO_PLACE ? -1 : (int)info.musicBlock,
	            (unsigned)info.musicSample, (unsigned)(osGetTime() - infoAt),
	            audioCurrentMusic()[0] ? audioCurrentMusic() : "none");
	if (info.music[0]) // (from the place it's got to: both 3DSes on the same beat)
		audioPlayMusicFrom(info.music, info.musicIntro != 0, info.musicLoop != 0,
		                   info.musicVolume > 0 ? info.musicVolume : 1, info.musicBlock, info.musicSample, infoAt);
	else
		audioStopMusic(0.3f);
	return true;
}

// ...then this 3DS's player added as the host adds it, and the lockstep's next session
static void joinerFinish(const JoinEnv* e, GameCoop* coop, Scene* scene)
{
	for (int k = 0; k < coop->players && k < SCENE_MAX_PLAYERS; k++) // (one picking its hero again after a continue)
		if (k != coop->local && gContPicking[k])
			coop->picking |= 1u << k;
	joinAddPicker(e, scene, coop->local, &coop->controls[coop->local]);
	for (int k = 0; k < coop->players && k < SCENE_MAX_PLAYERS; k++) // (...its panel picking here too, where it is there)
		if (k != coop->local && gContPicking[k])
			pickShow(e, k);
	joinStartSession(coop, coop->joinSession);
	coop->joining = false;
	playlogFlush();
}

// The stage loop's: the host's state taken in, the playing room's graphics, P1's HUD as it has it, the player in
static bool joinerTakeGame(const JoinEnv* e, GameCoop* coop, Scene** scene, StageCamera** cam, Stage** st)
{
	if (!joinerReceiveState(coop))
		return false;
	takeSnapshotRoom(scene, cam, st);
	hudStart(e->hud, *scene, &gPlayer);
	hudCoopStart(e->hud);
	if (gRoom)
		hudRoomChanged(e->hud);
	joinerFinish(e, coop, *scene);
	return true;
}
