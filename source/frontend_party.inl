// The multiplayer dash (MultiplayerDash, GameContextManager.MultiDash) over the main menu and the character select: its
// button at the screen's bottom left (Y: "Party Up", or the party's state) and the panel it slides in, to create a party,
// find one nearby and join it, and see who's in it. Part of frontend.c.
//
// The party's the 3DS's local wireless (party.c), so of the game's dash there's what that has: no account to sign in to,
// no invites, party codes or cross-play, and no public or private parties (Create party makes it at once: no SelectMode).
// Join Friends lists the parties nearby (the character select has no Find Players here). The panel's at the 3DS screen's
// left edge, as it's at the game's; its lists are as far from the top as the game's, its messages 15 px up, in the
// middle (the game's screen is 30 px higher).

enum { DASH_HIDDEN, DASH_SHOW, DASH_MAIN, DASH_ONLINE, DASH_JOIN_GAME, DASH_JOINING, DASH_CREATING, DASH_HIDE };
enum { DASH_ITEM_CREATE, DASH_ITEM_JOIN, DASH_ITEM_COUNT };
static const char* const kDashItemIds[DASH_ITEM_COUNT] = { "mnuOnlineModeCreateLobby", "mnuOnlineModeJoinFriends" };

#define DASH_SLIDE       0.3f   // (SLIDE_IN_DURATION)
#define DASH_REFRESH     5.0f   // (RefreshGames: the search can be made again after this)
#define DASH_OY          (-15.0f)
#define DASH_GAMES_SHOWN 4      // (GameList.MaxShownItems 5: the 3DS's screen has room for 4)
#define DASH_SKIP        "InviteNotif,LobbyMode,FriendsList,InviteList,LoginMode,LobbyCodeInputGroup,LobbyCode,CustomGameOverview"
#define DASH_BUTTON_COLOR C2D_Color32(0, 80, 208, 255) // (its ButtonDisplay's TextOutlineColor)

static struct {
	FeMenu*     m;
	int         dash, fade, onlineState, status, searching, noGames, playerList, mainList, gameList, tooltip, tip, refresh;
	int         cursorSet, cursorBlue, cursorLobby, stripesSet, stripesLobby;
	uint32_t    cursorFrame, cursorBlueFrame, cursorLobbyFrame, stripesFrame, stripesLobbyFrame;
	ButtonGlyph y, l, x, party, refreshIcon, bubble, bubbleTip;
	MainPopup   popup;
	bool        visible, canCreate, canJoin;
	int         difficulty;     // (the game's the party would be for)
	int         state, previous;
	float       timer, x0, pos; // the slide: from where, and where the panel is
	float       width;
	int         mainSelection, playerSelection, gameSelection, gameBase;
	int         members;        // (the party's, as the list has them)
	bool        listed;         // (the search's done)
	float       refreshTimer;
} gDash;

enum { DASH_POPUP_NOTE = 100, DASH_POPUP_KICK };

// A 3DS's name as the game's fonts can write it (a letter they haven't left out; none left: "3DS")
static void partyName(const char* in, char* out, size_t size)
{
	const GameFont* a = font("NutshellNewsOutline");
	const GameFont* b = font("AverageJoe");
	size_t n = 0;
	bool any = false;
	for (const uint8_t* p = (const uint8_t*)in; *p;) {
		int len = *p < 0x80 ? 1 : *p < 0xE0 ? 2 : *p < 0xF0 ? 3 : 4;
		uint32_t code = len == 1 ? *p : len == 2 ? *p & 0x1F : len == 3 ? *p & 0x0F : *p & 0x07;
		int k = 1;
		for (; k < len && (p[k] & 0xC0) == 0x80; k++)
			code = code << 6 | (p[k] & 0x3F);
		bool drawn = code == ' ' || (code != '[' && a && b && fontGlyphHeight(a, code) > 0 && fontGlyphHeight(b, code) > 0);
		if (k == len && drawn && n + (size_t)len < size) {
			memcpy(out + n, p, (size_t)len);
			n += (size_t)len;
			any |= code != ' ';
		}
		p += k;
	}
	out[n] = 0;
	if (!any)
		snprintf(out, size, "3DS");
}

static void dashList(FeMenu* m, int i, float x, float y);

static void dashNinePatch(FeMenu* m, int i, float x, float y) // (TooltipNinePatch: BubbleNinePatch, its margins)
{
	const MenuControlData* d = &m->menu.controls[i];
	drawNinePatchMargins(&gDash.bubble, 40, 32, 17, 15, x + (float)d->box[0], y + (float)d->box[1], (float)d->box[2], (float)d->box[3]);
}

static void dashTexture(FeMenu* m, int i, float x, float y)
{
	(void)m;
	(void)i;
	drawGlyph(&gDash.bubbleTip, x, y);
}

static void dashShowCtl(int i, bool visible)
{
	if (i >= 0)
		gDash.m->ctl[i].visible = visible;
}

// MultiplayerDash.Init and Reset: with the menus (without its layout in the data, an older build's: no dash)
// (preload: everything's sheets now, kept (the menus'); else as they're drawn, freed with the menu: the pause menu's, in
// a stage's memory)
static void dashLoad(bool preload)
{
	memset(&gDash, 0, sizeof(gDash));
	gDash.popup = (MainPopup){ .dialog = -1, .box = -1, .titleSection = -1, .titleText = -1, .forWhat = -1, .slot = 4 };
	FeMenu* m = gDash.m = gMenus[3] = menuOpenEx("MultiplayerDash", NULL, DASH_SKIP);
	if (!m)
		return;
	gDash.dash = find(m, "Dash", -1);
	gDash.fade = find(m, "GrayFade", -1);
	gDash.onlineState = find(m, "OnlineState", -1);
	gDash.status = find(m, "StatusMessage", -1);
	gDash.searching = find(m, "Searching", -1);
	gDash.noGames = find(m, "NoGamesFound", -1);
	gDash.playerList = find(m, "PlayerList", -1);
	gDash.mainList = find(m, "MainMenu", -1);
	gDash.gameList = find(m, "GameList", -1);
	gDash.tooltip = find(m, "MainMenuToolTip", -1);
	gDash.tip = find(m, "MainMenuTip", -1);
	gDash.refresh = find(m, "ButtonRefresh", -1);
	if (gDash.dash < 0 || gDash.onlineState < 0 || m->ctl[gDash.dash].set < 0) {
		menuClose(m);
		gDash.m = gMenus[3] = NULL;
		return;
	}
	for (int i = 0; preload && i < m->count; i++)
		if (m->ctl[i].set >= 0)
			preloadSet(gSets[m->ctl[i].set].path, gSets[m->ctl[i].set].row);
	const int lists[] = { gDash.playerList, gDash.mainList, gDash.gameList };
	for (int k = 0; k < 3; k++)
		if (lists[k] >= 0)
			m->ctl[lists[k]].dy = -DASH_OY;
	m->drawSelection = dashList;
	m->drawNinePatch = dashNinePatch;
	m->drawTexture = dashTexture;
	const char* cursor = "anim/Menu/Common/Cursor/Cursor.anm";
	const char* stripes = "anim/Menu/Common/Stripes/Stripes.anm";
	gDash.cursorSet = loadListAnimNamed(cursor, "Left", &gDash.cursorFrame);
	gDash.cursorBlue = loadListAnimNamed(cursor, "Leftblue", &gDash.cursorBlueFrame);
	gDash.cursorLobby = loadListAnimNamed(cursor, "Lobbyoverview", &gDash.cursorLobbyFrame);
	gDash.stripesSet = loadListAnimNamed(stripes, "Left", &gDash.stripesFrame);
	gDash.stripesLobby = loadListAnimNamed(stripes, "Lobbyoverview", &gDash.stripesLobbyFrame);
	// (the heroes' small portraits, in the palette each starts in: another's is loaded as it's shown)
	if (preload)
		preloadSet("anim/Menu/LevelComplete/LevelComplete.anm", 1);
	for (int i = 0; preload && i < gCharCount; i++) {
		char path[96];
		snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%s/%s.anm", gChars[i].internalName, gChars[i].internalName);
		preloadSet(path, 1);
	}
	loadGlyph(&gDash.y, "ButtonY");
	loadGlyph(&gDash.l, "ButtonLB");
	loadGlyph(&gDash.x, "ButtonX");
	loadGlyph(&gDash.party, "Party");
	loadGlyph(&gDash.refreshIcon, "Refresh");
	loadGlyph(&gDash.bubble, "BubbleNinePatch");
	loadGlyph(&gDash.bubbleTip, "BubbleTip_Left");
	gDash.width = (float)gSets[m->ctl[gDash.dash].set].view.frames[animatorFrame(&m->ctl[gDash.dash].anim)].rectW;
	gDash.pos = -gDash.width;
	dashShowCtl(gDash.dash, false);
	dashShowCtl(gDash.fade, false);
	gDash.state = DASH_HIDDEN;
}

static void dashFree(void)
{
	freeGlyph(&gDash.y);
	freeGlyph(&gDash.l);
	freeGlyph(&gDash.x);
	freeGlyph(&gDash.party);
	freeGlyph(&gDash.refreshIcon);
	freeGlyph(&gDash.bubble);
	freeGlyph(&gDash.bubbleTip);
	freeGlyph(&gDash.popup.window);
	menuClose(gDash.popup.m);
	menuClose(gDash.m);
	gMenus[3] = gMenus[4] = NULL;
	memset(&gDash, 0, sizeof(gDash));
	gDash.popup.forWhat = -1;
}

static bool dashThere(void) { return gDash.m != NULL; }

static void dashShow(bool visible, bool canCreate, int difficulty) // (Visible; DisableGameCreation)
{
	gDash.visible = visible && gDash.m;
	gDash.canCreate = canCreate;
	gDash.canJoin = true;
	gDash.difficulty = difficulty;
}

// Whether the menu behind gets no input: the panel's in (HasFocus), or a popup of its own is up
static bool dashHasFocus(void) { return gDash.m && (gDash.state != DASH_HIDDEN || gDash.popup.forWhat >= 0); }

static void dashUpdateMainSelection(void) // (UpdateMainMenuSelection: a disabled item's tooltip)
{
	bool disabled = gDash.mainSelection == DASH_ITEM_CREATE && !gDash.canCreate;
	dashShowCtl(gDash.tooltip, disabled);
	if (disabled && gDash.tooltip >= 0 && gDash.tip >= 0) {
		setDialogText(gDash.m, gDash.tip, str("mnuTipDisabledCreateGame"));
		const MenuControlData* c = gDash.m->menu.controls;
		// (its group's place: the item's, 110 to the right; what's in it moves with it. The text centered up and down)
		float dx = c[gDash.mainList].x + 110 - c[gDash.tooltip].x;
		float dy = c[gDash.mainList].y - DASH_OY + 24.0f * (float)gDash.mainSelection - c[gDash.tooltip].y;
		for (int i = 0; i < gDash.m->count; i++)
			if (i == gDash.tooltip || menuIsInside(&gDash.m->menu, i, gDash.tooltip)) {
				gDash.m->ctl[i].dx = dx;
				gDash.m->ctl[i].dy = dy;
			}
		const Dialog* g = gDash.m->ctl[gDash.tip].dialog;
		if (g) // (CenterTextVertical: the box 42 high, its lines 14 apart)
			gDash.m->ctl[gDash.tip].dy += floorf((42.0f - 14.0f * (float)g->lineCount) / 2);
	}
}

static void dashSearch(void) // (RefreshGames, StartSearchGame)
{
	gDash.refreshTimer = DASH_REFRESH;
	gDash.listed = false;
	gDash.gameSelection = gDash.gameBase = 0;
	dashShowCtl(gDash.searching, true);
	dashShowCtl(gDash.noGames, false);
	partySearch();
}

static void dashChange(int state) // (FSM.ChangeState: the state's end, UpdateVisility, the next one's start)
{
	if (gDash.state == DASH_JOIN_GAME && state != DASH_JOINING)
		partySearchEnd();
	gDash.previous = gDash.state;
	gDash.state = state;
	dashShowCtl(gDash.playerList, state == DASH_ONLINE);
	dashShowCtl(gDash.gameList, state == DASH_JOIN_GAME);
	dashShowCtl(gDash.mainList, state == DASH_MAIN);
	dashShowCtl(gDash.status, state == DASH_JOINING || state == DASH_CREATING);
	dashShowCtl(gDash.tooltip, false);
	dashShowCtl(gDash.searching, false);
	dashShowCtl(gDash.noGames, false);
	switch (state) {
	case DASH_HIDDEN:
		dashShowCtl(gDash.dash, false);
		dashShowCtl(gDash.fade, false);
		break;
	case DASH_SHOW:
	case DASH_HIDE:
		gDash.timer = DASH_SLIDE;
		gDash.x0 = gDash.pos;
		dashShowCtl(gDash.dash, true);
		dashShowCtl(gDash.fade, true);
		break;
	case DASH_MAIN:
		if (gDash.previous == DASH_SHOW)
			gDash.mainSelection = gDash.canCreate ? DASH_ITEM_CREATE : DASH_ITEM_JOIN; // (the first one not disabled)
		dashUpdateMainSelection();
		break;
	case DASH_ONLINE:
		gDash.playerSelection = 0;
		gDash.members = partyCount();
		break;
	case DASH_JOIN_GAME:
		dashSearch();
		break;
	case DASH_JOINING:
	case DASH_CREATING:
		if (gDash.status >= 0)
			snprintf(gDash.m->ctl[gDash.status].text, sizeof(gDash.m->ctl[0].text), "%s",
			         str(state == DASH_JOINING ? "mnuNetStateJoining" : "mnuNetStateCreatingGame"));
		break;
	}
}

// The menu behind switching to another context (ContextManager.Loading): the panel out
static void dashLeaving(void)
{
	if (gDash.m && gDash.state != DASH_HIDDEN && gDash.state != DASH_SHOW && gDash.state != DASH_HIDE)
		dashChange(DASH_HIDE);
}

static void dashNote(int note)
{
	const char* text = NULL;
	switch (note) {
	case PARTY_NOTE_DISCONNECTED: text = str("mnuNetworkDisconnected"); break;
	case PARTY_NOTE_KICKED:       text = str("mnuNetworkKickedFromGame"); break;
	case PARTY_NOTE_FULL:         text = str("mnuNetworkGameFull"); break;
	// (the port's own)
	case PARTY_NOTE_LEFT:         text = "The other player has left the party."; break;
	case PARTY_NOTE_VERSION:      text = "Failed to join game.\nBoth systems need the same version of TMN3DS and the same game data."; break;
	case PARTY_NOTE_WIRELESS:     text = "Local wireless isn't available.\nCheck that wireless is switched on."; break;
	case PARTY_NOTE_DESYNC:       text = "The two systems went out of sync, so the game had to end."; break;
	case PARTY_NOTE_CLOSED:       text = "Failed to join game.\nThe game can't be joined any more."; break;
	}
	if (text && text[0])
		mainPopupShow(&gDash.popup, NULL, text, DASH_POPUP_NOTE);
}

// MultiplayerDash.Tick, after the menu behind's (`active`: that menu's taking input, or would if the dash hadn't it).
// True: this 3DS's player's joined a party, its character select next (GameInfo.ReadJoinGame: SwitchToContext).
static bool dashTick(u32 down, bool active)
{
	partyUpdate();
	if (!gDash.m)
		return false;
	FeMenu* m = gDash.m;
	if (!active)
		down = 0;
	bool joined = false;
	if (gDash.popup.forWhat >= 0) { // (over it all; the menus go on behind it: tickBaseContext)
		if (gDash.popup.forWhat == DASH_POPUP_KICK && (down & KEY_A))
			partyKick();
		if (down & (gDash.popup.forWhat == DASH_POPUP_KICK ? KEY_A | KEY_B : KEY_A))
			gDash.popup.forWhat = -1;
		down = 0;
	} else if (active) {
		dashNote(partyTakeNote());
		if (gDash.popup.forWhat >= 0)
			down = 0;
	}
	int party = partyState();
	switch (gDash.state) {
	case DASH_HIDDEN:
		if (gDash.visible && (down & KEY_Y))
			dashChange(DASH_SHOW);
		break;
	case DASH_SHOW:
	case DASH_HIDE: {
		gDash.timer -= FRAME_TIME;
		float p = 1.0f - gDash.timer / DASH_SLIDE, to = gDash.state == DASH_SHOW ? 0 : -gDash.width;
		p = p < 0 ? 0 : p > 1 ? 1 : p;
		gDash.pos = gDash.x0 + (to - gDash.x0) * (float)(-0.5 * (cos(M_PI * (double)p) - 1.0)); // (EaseInOut, Sine)
		if (gDash.timer > 0)
			break;
		if (gDash.state == DASH_HIDE)
			dashChange(DASH_HIDDEN);
		else if (party == PARTY_ONLINE)
			dashChange(DASH_ONLINE);
		else if (party == PARTY_JOINING)
			dashChange(DASH_JOINING);
		else if (party == PARTY_CREATING)
			dashChange(DASH_CREATING);
		else
			dashChange(DASH_MAIN);
		break;
	}
	case DASH_MAIN:
		if (down & (KEY_UP | KEY_DOWN)) {
			gDash.mainSelection = (gDash.mainSelection + 1) % DASH_ITEM_COUNT; // (two items: either way's the other)
			dashUpdateMainSelection();
			playSound("Menus\\MainMenu_Move");
		} else if ((down & KEY_A) && (gDash.mainSelection != DASH_ITEM_CREATE || gDash.canCreate) &&
		           (gDash.mainSelection != DASH_ITEM_JOIN || gDash.canJoin)) {
			playSound("Menus\\MainMenu_Confirm");
			if (gDash.mainSelection == DASH_ITEM_CREATE) {
				partyCreate(gDash.difficulty);
				dashChange(DASH_CREATING);
			} else
				dashChange(DASH_JOIN_GAME);
		} else if (down & KEY_B) {
			playSound("Menus\\MainMenu_Back");
			dashChange(DASH_HIDE);
		}
		break;
	case DASH_ONLINE: {
		if (party != PARTY_ONLINE) {
			dashChange(DASH_MAIN);
			break;
		}
		// (the members, then Disconnect)
		int count = partyCount() + 1;
		if (gDash.members != count - 1) { // (one more or one less: the selection stays on its item; a gone one's, the host)
			if (gDash.playerSelection == gDash.members)
				gDash.playerSelection = count - 1;
			else if (gDash.playerSelection >= count - 1)
				gDash.playerSelection = 0;
			gDash.members = count - 1;
		}
		bool member = gDash.playerSelection < count - 1;
		if (down & (KEY_UP | KEY_DOWN)) {
			gDash.playerSelection = (gDash.playerSelection + ((down & KEY_DOWN) ? 1 : count - 1)) % count;
			playSound("Menus\\MainMenu_Move");
		} else if (!member && (down & KEY_A)) { // (DisconnectSelected)
			playSound("Menus\\MainMenu_Confirm");
			partyLeave();
			dashChange(DASH_MAIN);
		} else if (member && gDash.playerSelection == 1 && partyIsHost() && (down & KEY_X)) { // (the guest: its kick)
			char name[PARTY_NAME], text[256];
			partyName(partyMember(1)->name, name, sizeof(name));
			format1(text, sizeof(text), str("mnuNetworkKickWarning"), name);
			mainPopupShow(&gDash.popup, NULL, text, DASH_POPUP_KICK);
		} else if (down & KEY_B) {
			playSound("Menus\\MainMenu_Back");
			dashChange(DASH_HIDE);
		}
		break;
	}
	case DASH_JOIN_GAME: {
		if (!gDash.listed && !partySearching()) { // (IsLobbyListReady)
			gDash.listed = true;
			dashShowCtl(gDash.searching, false);
			dashShowCtl(gDash.noGames, partyFoundCount() == 0);
		}
		int count = gDash.listed ? partyFoundCount() : 0;
		if (gDash.listed)
			gDash.refreshTimer -= FRAME_TIME;
		if (count > 1 && (down & (KEY_UP | KEY_DOWN))) {
			gDash.gameSelection = (gDash.gameSelection + ((down & KEY_DOWN) ? 1 : count - 1)) % count;
			if (gDash.gameSelection < gDash.gameBase)
				gDash.gameBase = gDash.gameSelection;
			if (gDash.gameSelection >= gDash.gameBase + DASH_GAMES_SHOWN)
				gDash.gameBase = gDash.gameSelection - DASH_GAMES_SHOWN + 1;
			playSound("Menus\\MainMenu_Move");
		} else if (count > 0 && (down & KEY_A)) {
			playSound("Menus\\MainMenu_Confirm");
			if (partyJoin(gDash.gameSelection))
				dashChange(DASH_JOINING);
		} else if ((down & KEY_L) && gDash.listed && gDash.refreshTimer <= 0) {
			dashSearch();
		} else if (down & KEY_B) {
			playSound("Menus\\MainMenu_Back");
			dashChange(DASH_MAIN);
		}
		break;
	}
	case DASH_JOINING:
		if (party == PARTY_ONLINE) { // (the host's character select: the dash out as its context loads)
			joined = true;
			dashChange(DASH_HIDE);
		} else if (party == PARTY_OFFLINE) {
			dashChange(DASH_MAIN);
		} else if (down & KEY_B) { // (the game asks first: given up at once here)
			playSound("Menus\\MainMenu_Back");
			partyLeave();
			dashChange(DASH_MAIN);
		}
		break;
	case DASH_CREATING:
		if (party == PARTY_ONLINE)
			dashChange(DASH_ONLINE);
		else if (party == PARTY_OFFLINE)
			dashChange(DASH_MAIN);
		else if (down & KEY_B) {
			playSound("Menus\\MainMenu_Back");
			dashChange(DASH_HIDE);
		}
		break;
	}
	menuTick(m, FRAME_TIME);
	return joined;
}

// A small portrait (Menu/LevelComplete's): the hero's in its palette, or "Unknown" (hero -1), "Openslot" (-2)
static void dashPortrait(int hero, int palette, float x, float y)
{
	char path[96] = "anim/Menu/LevelComplete/LevelComplete.anm", name[48];
	snprintf(name, sizeof(name), hero == -2 ? "Openslot" : "Unknown");
	if (hero >= 0 && hero < gCharCount) {
		snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%s/%s.anm", gChars[hero].internalName, gChars[hero].internalName);
		snprintf(name, sizeof(name), "%sportrait", gChars[hero].internalName);
	}
	int s = loadSet(path, hero >= 0 && !gForceClassicPalette && palette > 0 ? palette : 1);
	int a = s >= 0 ? animFind(&gSets[s].data, name) : -1;
	if (a >= 0)
		animDrawFrame(&gSets[s].view, 0, gSets[s].data.anims[a].firstFrame, floorf(x), floorf(y), DEPTH, false);
}

static void dashCursor(int set, uint32_t frame, float x, float y)
{
	if (set >= 0)
		animDrawFrame(&gSets[set].view, 0, frame, floorf(x), floorf(y), DEPTH, false);
}

// A line of a list's item, in its font's selected or other look (DISPLAYNAME_*_FONT; PRESENCE_FONT the same in both)
static void dashText(const char* name, const char* text, float x, float y, u32 color)
{
	const GameFont* f = font(name);
	if (f)
		menuDrawTextAligned(f, text, x, y, 0, 1, color, C2D_Color32(0, 0, 0, 255));
}

// SelectionMenuControl.Render for the dash's lists
static void dashList(FeMenu* m, int i, float x, float y)
{
	(void)m;
	if (i == gDash.mainList) { // (centered; a disabled item in TextDisabled, the cursor blue on it)
		for (int pass = 0; pass < 2; pass++) // (the cursor first, then the items over it)
			for (int k = 0; k < DASH_ITEM_COUNT; k++) {
				float iy = y + 24.0f * (float)k;
				bool selected = k == gDash.mainSelection, disabled = k == DASH_ITEM_CREATE && !gDash.canCreate;
				if (pass == 0) {
					if (selected)
						dashCursor(disabled ? gDash.cursorBlue : gDash.cursorSet, disabled ? gDash.cursorBlueFrame : gDash.cursorFrame,
						           x - 124, iy - 6);
					else
						dashCursor(gDash.stripesSet, gDash.stripesFrame, x - 124, iy - 7);
					continue;
				}
				const GameFont* f = font(selected && !disabled ? "BigAppleEmboss" : "BigAppleOutline");
				char buf[64];
				snprintf(buf, sizeof(buf), "%s", str(kDashItemIds[k]));
				upper(buf);
				if (f)
					menuDrawTextAligned(f, buf, x, iy, 1, 1, disabled ? C2D_Color32(60, 188, 252, 255)
					                                                  : selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED,
					                    C2D_Color32(0, 0, 0, 255));
			}
	} else if (i == gDash.playerList) {
		// The members (CharacterNetworkUserSelectionItem: the host's crown, the hero's portrait, the name), then
		// Disconnect, a line apart from the last place (the game's Invite's between them)
		int count = partyCount();
		for (int k = 0; k <= count; k++) {
			bool selected = k == gDash.playerSelection;
			float iy = y + 24.0f * (float)(k < count ? k : PARTY_MAX + 1);
			if (selected)
				dashCursor(gDash.cursorSet, gDash.cursorFrame, x - 42, iy - 6);
			else
				dashCursor(gDash.stripesSet, gDash.stripesFrame, x - 42, iy - 7);
			u32 color = selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED;
			if (k == count) {
				dashText(selected ? "BigAppleEmboss" : "BigAppleOutline", str("mnuDisconnect"), x, iy, color);
				continue;
			}
			const PartyMember* p = partyMember(k);
			dashPortrait(p->selected, p->palette, x, iy - 5);
			if (k == 0) {
				int icons = loadSet("anim/Menu/Common/Icons/Icons.anm", 1);
				int a = icons >= 0 ? animFind(&gSets[icons].data, "host") : -1;
				if (a >= 0)
					animDrawFrame(&gSets[icons].view, 0, gSets[icons].data.anims[a].firstFrame, floorf(x - 40), floorf(iy - 1), DEPTH, false);
			}
			char name[PARTY_NAME];
			partyName(p->name, name, sizeof(name));
			dashText(selected ? "NutshellNewsEmboss" : "NutshellNewsOutline", name, x + 12, iy - 2, color);
		}
	} else if (i == gDash.gameList && gDash.listed) {
		// The parties (GameLobbySelectionItem): the host's name, the mode, the difficulty; its members' portraits
		int count = partyFoundCount();
		for (int n = 0; n < DASH_GAMES_SHOWN && gDash.gameBase + n < count; n++) {
			const PartyFound* g = partyFoundAt(gDash.gameBase + n);
			bool selected = gDash.gameBase + n == gDash.gameSelection;
			float iy = y + 48.0f * (float)n;
			if (selected)
				dashCursor(gDash.cursorLobby, gDash.cursorLobbyFrame, x - 42, iy - 6);
			else
				dashCursor(gDash.stripesLobby, gDash.stripesLobbyFrame, x - 42, iy - 7);
			u32 color = selected ? MENU_TEXT_SELECTED : MENU_TEXT_DESELECTED;
			char name[PARTY_NAME];
			partyName(g->name, name, sizeof(name));
			float ty = iy - 4; // (TextOffset)
			dashText(selected ? "NutshellNewsEmboss" : "NutshellNewsOutline", name, x, ty, color);
			if (!g->same) { // (the port's: another version's, its party's not known)
				dashText("AverageJoe", "Different version", x, ty + 14, color);
				continue;
			}
			dashText("AverageJoe", str(g->mode == PARTY_SURVIVAL ? "mnuSurvivalMode" : g->story ? "mnuStoryMode" : "mnuArcadeMode"),
			         x, ty + 14, color);
			dashText("AverageJoe", str(kDifficultyIds[g->difficulty]), x, ty + 28, color);
			float px = x + 178 - 10 * PARTY_MAX;
			for (int k = PARTY_MAX - 1; k >= 0; k--, px += 10)
				dashPortrait(k < g->members ? g->hero[k] : -2, g->palette[k], px, ty + 7);
		}
	}
}

// ButtonControl.Render: the button, then the text (upper case) over its drop shadow, its outline the control's
static void drawButtonText(const ButtonGlyph* g, const char* text, float x, float y, int alignment, u32 outline)
{
	const GameFont* f = font("NutshellNewsOutline");
	if (!g->ok || !f)
		return;
	char buf[64];
	snprintf(buf, sizeof(buf), "%s", text);
	upper(buf);
	float width = fontMeasureWidth(f, buf) + (float)g->w + 2;
	if (alignment == 1)
		x -= (float)((int)width / 2);
	float tx = x + (float)g->w + kTextOffset[0], ty = y + kTextOffset[1];
	menuDrawTextAligned(f, buf, tx, ty + 1, 0, 1, C2D_Color32(0, 0, 0, 255), outline);
	menuDrawTextAligned(f, buf, tx, ty, 0, 1, C2D_Color32(255, 255, 255, 255), outline);
	float by = -ceilf(((float)fontGlyphHeight(f, 'A') - (float)g->h) / 2.0f);
	drawGlyph(g, x, floorf(y + by) - (float)g->h - 1);
}

// The state's button (UpdateStatus: "Party Up", "Creating Party", "Joining", "In Party" and how many are in it), at the
// 3DS screen's bottom left as it's at the game's; not under a section of its own (the lair's...)
// (its button and the party's state: the dash's glyphs, or the pause menu's before the dash is loaded)
static void dashDrawStateWith(const ButtonGlyph* glyphY, const ButtonGlyph* glyphParty)
{
	int party = partyState();
	const char* id = party == PARTY_ONLINE ? "mnuNetStateOnline" : party == PARTY_JOINING ? "mnuNetStateJoining"
	               : party == PARTY_CREATING ? "mnuNetStateCreatingGame" : "mnuNetStateOffline";
	u32 outline = C2D_Color32(0, 80, 205, 255);
	float x = 9, y = (float)SCREEN_H - 9;
	if (party != PARTY_ONLINE) {
		drawButtonText(glyphY, str(id), x, y, 0, outline);
		return;
	}
	const GameFont* f = font("NutshellNewsOutline");
	char buf[48], count[16];
	snprintf(buf, sizeof(buf), "%s (", str(id));
	upper(buf);
	drawButtonText(glyphY, buf, x, y, 0, outline);
	if (!f || !glyphY->ok || !glyphParty->ok)
		return;
	float tx = x + (float)glyphY->w + kTextOffset[0] + fontMeasureWidth(f, buf), ty = y + kTextOffset[1];
	int ah = fontGlyphHeight(f, 'A');
	drawGlyph(glyphParty, tx, ty - (float)glyphParty->h - (float)(int)((float)(ah - glyphParty->h) / 2.0f) - 1);
	tx += (float)glyphParty->w + 1;
	snprintf(count, sizeof(count), "%d)", partyCount());
	menuDrawTextAligned(f, count, tx, ty + 1, 0, 1, C2D_Color32(0, 0, 0, 255), outline);
	menuDrawTextAligned(f, count, tx, ty, 0, 1, C2D_Color32(255, 255, 255, 255), outline);
}

static void dashDrawState(void) { dashDrawStateWith(&gDash.y, &gDash.party); }

// MultiplayerDash.Render, over the menu behind; then its popup (and its prompts while it has the input)
static void dashDraw(void)
{
	FeMenu* m = gDash.m;
	if (!m)
		return;
	if (gDash.visible)
		dashDrawState();
	if (gDash.state != DASH_HIDDEN) {
		// (the grey over the whole 3DS screen; the panel and what's in it from the screen's left edge)
		bool fade = gDash.fade >= 0 && m->ctl[gDash.fade].visible;
		if (fade && m->ctl[gDash.fade].set >= 0)
			animDrawFrame(&gSets[m->ctl[gDash.fade].set].view, 0, animatorFrame(&m->ctl[gDash.fade].anim), 0, 0, DEPTH, false);
		dashShowCtl(gDash.fade, false);
		dashShowCtl(gDash.onlineState, false);
		dashShowCtl(gDash.refresh, false);
		menuDraw(m, floorf(gDash.pos), DASH_OY);
		dashShowCtl(gDash.fade, fade);
		if (gDash.state == DASH_JOIN_GAME && gDash.listed && gDash.refreshTimer <= 0 && gDash.l.ok && gDash.refreshIcon.ok) {
			// (ButtonRefresh: L, then its text, the refresh icon, 8 px up: its picture's at its texture's bottom; at the
			// panel's bottom)
			const GameFont* f = font("NutshellNewsOutline");
			float rx = 240 - floorf((float)(gDash.l.w + gDash.refreshIcon.w) / 2), ry = (float)SCREEN_H - 9;
			int ah = f ? fontGlyphHeight(f, 'A') : 0;
			drawButtonText(&gDash.l, "", rx, ry, 0, DASH_BUTTON_COLOR);
			drawGlyph(&gDash.refreshIcon, rx + (float)gDash.l.w + kTextOffset[0],
			          ry + kTextOffset[1] - (float)gDash.refreshIcon.h - (float)(int)((float)(ah - gDash.refreshIcon.h) / 2.0f) - 9);
		}
	}
	if (gDash.popup.forWhat >= 0) {
		mainPopupDraw(&gDash.popup, (float)(SCREEN_W - HUD_W) / 2, (float)(SCREEN_H - HUD_H) / 2);
		drawPrompts(true, gDash.popup.forWhat == DASH_POPUP_KICK);
	} else if (gDash.state != DASH_HIDDEN && gDash.state != DASH_SHOW && gDash.state != DASH_HIDE) {
		// (UpdateLobbyInfo: on a member no Accept, and the host's Kick on its guest)
		Prompt p[3];
		int n = 0;
		bool member = gDash.state == DASH_ONLINE && gDash.playerSelection < partyCount();
		if (member && gDash.playerSelection == 1 && partyIsHost())
			p[n++] = (Prompt){ &gDash.x, NULL, str("mnuNetworkKick") };
		if (!member && gDash.state != DASH_JOINING && gDash.state != DASH_CREATING &&
		    (gDash.state != DASH_JOIN_GAME || (gDash.listed && partyFoundCount() > 0)))
			p[n++] = (Prompt){ &gButtonA, "OkWhite", NULL };
		p[n++] = (Prompt){ &gButtonB, "BackWhite", NULL };
		drawPromptRow(p, n, "NutshellNewsOutline", DASH_BUTTON_COLOR);
	}
}
