/* Checkpoint load, pause menu, GameState update, quit, main menu auto-continue, Steam join/version, state watch, NetIdle. Part of netplay.c (included in order). */
static void HookCheckpoint(void *game)
{
    if (me == 2 && live)
    {
        NetLog("# the guest loaded a checkpoint: the host's battle goes on — rejoining it instead");
        NetQuitToMenu();
        return;
    }
    NetLog("checkpoint");
    if (hosting) saveAfterCheckpoint = 1;
    realCheckpoint(game);
}

void NetLoadCheckpoint(void) { checkpointWanted = 1; }

/* The pause menu's System page (0x1bd130(menu), when it opens: shows "Load Checkpoint" [menu + 0xe8] and "Abort
 * Mission" [menu + 0xe0] in a battle, hidden = widget flags + 0x2c0 bit 4, bit 2 its shadow, 0x7535b0 = layout again).
 * A guest's checkpoint load or abort leaves the host's battle — the game went on as single-player (2026-11-28, laptop
 * test 9): the guest's are hidden; the host's work and the guest follows them. */
typedef void (*PauseSystem_t)(void *menu);
typedef void (*LayoutDirty_t)(void *widget);
static PauseSystem_t realPauseSystem;
#define RVA_PauseSystem 0x1bd130
#define RVA_LayoutDirty 0x7535b0

static void HookPauseSystem(void *menu)
{
    realPauseSystem(menu);
    if (me != 2 || !live) return;
    DWORD dirty = ExeRva(RVA_LayoutDirty);
    static const int buttons[] = { 0xe8, 0xe0 };
    for (int i = 0; i < 2; i++)
    {
        __try
        {
            char *b = *(char **)((char *)menu + buttons[i]);
            if (!b) continue;
            unsigned *flags = (unsigned *)(b + 0x2c0);
            if (*flags & 4) continue;
            *flags |= 4 | 2;
            if (dirty) ((LayoutDirty_t)(base + dirty))(b);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
}

/* Byte offset just past the first `text` in this game's log from byte `from` on; 0 = not there. */
static long long NetLogFind(const char *text, long long from)
{
    if (!outPath[0]) return 0;
    HANDLE f = CreateFileW(outPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size;
    long long found = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart > from && size.QuadPart - from < 64 * 1024 * 1024)
    {
        LARGE_INTEGER at;
        at.QuadPart = from;
        SetFilePointerEx(f, at, NULL, FILE_BEGIN);
        size.QuadPart -= from;
        char *buf = (char *)malloc((size_t)size.QuadPart + 1);
        DWORD got = 0;
        if (buf && ReadFile(f, buf, (DWORD)size.QuadPart, &got, NULL))
        {
            buf[got] = 0;
            const char *hit = strstr(buf, text);
            if (hit) found = from + (hit - buf) + (long long)strlen(text);
        }
        free(buf);
    }
    CloseHandle(f);
    return found;
}

static int NetLogHasFrom(const char *text, long long from) { return NetLogFind(text, from) != 0; }

/* Each call needs a new occurrence: the search goes on past the last one taken (autopilot "over" per mission). */
int NetLogTake(const char *text)
{
    static long long taken;
    long long at = NetLogFind(text, taken);
    if (at) taken = at;
    return at != 0;
}

void NetQuitToMenu(void)
{
    if (!realGameUpdate) { NetLog("# ERROR: quit to the main menu: hook not installed"); return; }
    quitWanted = 1;
    quitFired = 0;
    NetLog("# asked to quit to the main menu");
}

/* GameState input pass 0xc1ca0 skips the sub's sailing step (0x6c5630) when 0x6ef420(mapUi) says a map menu is open;
 * mapUi = [[GameState+0xf0]+0x420] (map object), only on the map ([+0xe8] set, [+0x110] 2..3). Pure query. */
#define RVA_MapUiOpen 0x6ef420
typedef unsigned char (*MapUiOpen_t)(void *ui);
static void MapUiWatch(char *g)
{
    int open = 0, level = *(int *)(g + 0x110);
    mapWorldUi = NULL;
    DWORD fn = ExeRva(RVA_MapUiOpen);
    if (fn && (level == 2 || level == 3) && *(void **)(g + 0xe8))
        __try
        {
            char *map = *(char **)(g + 0xf0), *ui = map ? *(char **)(map + 0x420) : NULL;
            mapWorldUi = ui;
            open = ui && ((MapUiOpen_t)(base + fn))(ui);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { static int told; if (!told++) NetLog("# ERROR: map menu query faulted"); }
    if (open != mapUiOpen && me) NetLog("# map menu %s", open ? "open: sailing input free" : "closed");
    mapUiOpen = open;
}

static ULONG_PTR HookGameUpdate(void *game, void *dt)
{
    ULONG_PTR r = realGameUpdate(game, dt);
    /* skipUi is the battle HUD: dead once the battle object is gone or replaced (quit, next scene, Continue load) -
     * Skip/ConvWatch read it freed until the next scene's HUD came. A loading scene's HUD is half built: only while
     * its world updates. */
    static void *skipBattle;
    void *battleObj = *(void **)((char *)game + 0xc0);
    if (battleObj != skipBattle) { skipBattle = battleObj; skipUi = NULL; }
    if (worldTick && GetTickCount64() - worldTick < 300)
    {
        SkipWatch();
        ConvWatch();
    }
    menuSince = 0;
    gameTick = GetTickCount64();
    gameLevel = *(int *)((char *)game + 0x110);
    MapUiWatch((char *)game);
    int battle = *(int *)((char *)game + 0x110) <= 1, ticking = battleTick && GetTickCount64() - battleTick < 1000;
    if (saveAfterCheckpoint == 2 && battle && ticking && battleTick > checkpointSceneAt)
    {
        saveAfterCheckpoint = 0;
        *((unsigned char *)game + 0xb4) = 1;
        NetLog("# host: battle running again (checkpoint / loaded after the main menu): save asked for (the guest joins from it)");
    }
    if (saveForGuest && battle && ticking && hosting)
    {
        saveForGuest = 0;
        *((unsigned char *)game + 0xb4) = 1;
        NetLog("# host: the guest left the battle: save asked for (it comes back from that one)");
    }
    if (saveForGuest && !battle && gameLevel >= 2 && hosting)
    {
        /* World map (the guest's map digest differed): the game saves when 0xcc360 says it is safe. */
        saveForGuest = 0;
        *((unsigned char *)game + 0xb4) = 1;
        NetLog("# host: the guest rejoins on the map: save asked for (it comes back from that one)");
    }
    if (!battle && gameLevel >= 2 && hosting && NetTcpTakeFreshSave())
    {
        /* A guest's loader is joining: it gets this save, not the older one on disk (nettcp.c WaitFreshSave). */
        *((unsigned char *)game + 0xb4) = 1;
        NetLog("# host: a guest is joining on the map: save asked for (it joins from that one)");
    }
    switch (NetTcpFreshSaveResult())
    {
    case 1: NetLog("# host: the joining guest got the fresh map save"); break;
    case 2: NetLog("# ERROR: the map save for the joining guest wasn't written within 12 s: it got the older save"); break;
    }
    if (checkpointWanted && battle && ticking)
    {
        checkpointWanted = 0;
        DWORD cp = ExeRva(RVA_Checkpoint);
        if (cp && realCheckpoint) ((Checkpoint_t)(base + cp))(game);
        else NetLog("# ERROR: checkpoint: hook not installed");
    }
    DWORD fire = ExeRva(RVA_FireSignal);
    if (quitWanted && !quitFired && fire)
    {
        char *g = (char *)game;
        int level = *(int *)(g + 0x110);
        char *obj = level >= 0 && level <= 3 ? *(char **)(g + (level >= 2 ? 0xe8 : 0xc0)) : NULL;
        /* Firing as soon as the battle object exists crashed a guest whose battle was still loading: wait until the
         * battle / map runs frames (or the object has been there 5 s: a non-combat scene never sets battleTick). */
        static ULONGLONG told, objSince;
        ULONGLONG now = GetTickCount64();
        if (!obj) objSince = 0;
        else if (!objSince) objSince = now;
        int running = obj && (level >= 2 ? mapTick && now - mapTick < 1000 : ticking);
        int ready = obj && (running || now - objSince >= 5000);
        if (!ready && now - told > 2000)
        {
            told = now;
            NetLog("# quit waits: game state level %d, battle %p, map %p, running %d", level, *(void **)(g + 0xc0), *(void **)(g + 0xe8), running);
        }
        if (ready)
        {
            quitFired = 1;
            NetLog("# quit to the main menu from the %s", level >= 2 ? "world map" : "battle");
            ((FireSignal_t)(base + fire))(obj + 0x428);
        }
    }
    return r;
}

/* The player quit to the main menu (pause, Quit — or the dll asked for it: quitWanted). A guest's own quit (to rejoin
 * or follow the host) comes back by itself; one its player chose is told to the host, and the guest's slot gets the
 * host's save of the battle without Continue being pressed: the player's own Continue there joins the host again. A
 * host's quit from its battle sends the guest to the main menu too ("hostleft"). */
static ULONG_PTR HookQuit(void *game, void *a2, void *a3, void *a4)
{
    int ours = quitWanted, inBattle = battleTick && GetTickCount64() - battleTick < 2000;
    quitWanted = 0;
    if (me == 2 && inBattle)
    {
        leftMid = 1;
        userLeft = !ours;
        if (userLeft) NetTcpSend("left");
        NetLog(userLeft ? "# guest: the player left the battle for the main menu: Continue there joins the host's battle again"
                        : "# guest: left the battle for the main menu: Continue there joins the host's battle again");
    }
    if (me == 1 && inBattle && !ours) NetLog("hostleft");
    /* From the map / bar / submarine: the guest went on alone on its map, told nothing (2026-12-07). */
    /* saveForGuest: the guest waits in its menu for a save of the host's next map / battle (the host's Continue loads an
     * old one; without a new save the guest waited 90 s and Continued its own old slot). */
    if (me == 1 && hosting && !inBattle && !ours) { NetLog("hostmenu"); saveForGuest = 1; }
    /* Host: whatever it loads next (Continue) is an old save; a guest joining from it read the log from that old point
     * and replayed this "hostleft" again (in, then out — 2026-11-28, laptop test 6). A save once its next battle runs
     * puts the log byte the guest starts from after this. */
    if (me == 1 && hosting) saveAfterCheckpoint = 1;
    return realQuit(game, a2, a3, a4);
}

/* The guest's slot index (0-based) from its file name savegame_NNN.dat, -1 = not one. */
static int GuestSlotIndex(void)
{
    const wchar_t *p = wcsstr(guestSlotPath, L"savegame_");
    int n = -1;
    return p && swscanf(p + 9, L"%d", &n) == 1 ? n : -1;
}

static int hostSlotIndex = -1;   /* host: the slot whose save it shares (session "save" line) */
/* The slot Continue loads by itself: the guest's (the host's save is in it), the host's shared one. */
static int ContinueSlot(void) { return me == 1 ? hostSlotIndex : GuestSlotIndex(); }

/* Before the host's save first goes into this game's slot: the slot's old file into a save bank of the loader
 * (%APPDATA%\SWH2ModLoader\SaveBanks\<account>\auto coop <time>\savegame.dat + bank.txt, SaveBanks.cs format) —
 * a guest that came straight from Steam's "Join game" (no loader) may have its own campaign there. Once per game. */
static void BankGuestSlot(void)
{
    static int done;
    if (done) return;
    done = 1;
    if (GetFileAttributesW(guestSlotPath) == INVALID_FILE_ATTRIBUTES) return;
    const wchar_t *save = wcsstr(guestSlotPath, L"\\Save000\\");
    const wchar_t *acc = save;
    while (acc && acc > guestSlotPath && acc[-1] != L'\\') acc--;
    wchar_t account[64] = L"gog", dir[MAX_PATH], file[MAX_PATH];
    if (acc && save - acc > 0 && save - acc < 60 && iswdigit(*acc)) { wcsncpy(account, acc, save - acc); account[save - acc] = 0; }
    SYSTEMTIME t;
    GetLocalTime(&t);
    DWORD n = GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    if (!n || n > MAX_PATH - 120) return;
    wcscat(dir, L"\\SWH2ModLoader");
    CreateDirectoryW(dir, NULL);
    wcscat(dir, L"\\SaveBanks");
    CreateDirectoryW(dir, NULL);
    _snwprintf(dir + wcslen(dir), MAX_PATH - wcslen(dir), L"\\%s", account);
    CreateDirectoryW(dir, NULL);
    _snwprintf(dir + wcslen(dir), MAX_PATH - wcslen(dir), L"\\auto coop %04d-%02d-%02d %02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (!CreateDirectoryW(dir, NULL)) return;
    _snwprintf(file, MAX_PATH, L"%s\\savegame.dat", dir);
    int ok = CopyFileW(guestSlotPath, file, FALSE);
    wchar_t backup[MAX_PATH + 8];
    _snwprintf(backup, MAX_PATH + 8, L"%s.backup", guestSlotPath);
    _snwprintf(file, MAX_PATH, L"%s\\savegame.dat.backup", dir);
    CopyFileW(backup, file, FALSE);
    _snwprintf(file, MAX_PATH, L"%s\\bank.txt", dir);
    FILE *f = _wfopen(file, L"w");
    if (f)
    {
        SYSTEMTIME u;
        GetSystemTime(&u);
        fprintf(f, "slot=%d\nsaved=%04d-%02d-%02dT%02d:%02d:%02d.0000000Z\n", GuestSlotIndex(), u.wYear, u.wMonth, u.wDay, u.wHour, u.wMinute, u.wSecond);
        fclose(f);
    }
    NetLog(ok ? "# main menu: the old file of slot %d kept in the loader's save banks (auto coop ...)" : "# ERROR: main menu: slot %d could not be banked", GuestSlotIndex() + 1);
}

static ULONG_PTR HookMenuUpdate(void *menu, void *dt)
{
    ULONG_PTR r = realMenuUpdate(menu, dt);
    ULONGLONG now = GetTickCount64();
    MenuInfo();
    if (!menuSince) menuSince = now;
    gopCampaign = NULL;   /* the next Continue loads a new campaign */
    FollowForget();
    quitWanted = 0;
    DWORD flag = ExeRva(RVA_SlotsLoaded), load = ExeRva(RVA_LoadSlots);
    /* Once the game has read its slots itself (the menu's own job), a moment into the menu. */
    static ULONGLONG slotRetryAt;
    if (nextSave && guestSlotPath[0] && flag && load && base[flag] && now - menuSince > 1000 && now >= slotRetryAt)
    {
        BankGuestSlot();
        WriteCoopSlot();
        FILE *f = _wfopen(guestSlotPath, L"wb");
        DWORD openError = f ? 0 : GetLastError();
        int ok = f && fwrite(nextSave, 1, nextSaveLen, f) == (size_t)nextSaveLen;
        if (f) fclose(f);
        if (ok)
        {
            wchar_t backup[MAX_PATH + 8];
            _snwprintf(backup, MAX_PATH + 8, L"%s.backup", guestSlotPath);
            DeleteFileW(backup);
            ((LoadSlots_t)(base + load))();
            rejoinFrom = nextFrom;
            rejoinEnds = nextEnds;
            rejoinBattle = nextBattle;
            rejoinPending = 1;
            continueAt = userLeft ? 0 : now + 1500;
            NetLog(userLeft ? "# main menu: the host's save from its %s (host log byte %lld) is in this game's slot %d: Continue there joins it"
                            : "# main menu: the host's save from its %s (host log byte %lld) is in this game's slot %d", nextBattle ? "battle" : "map", nextFrom, GuestSlotIndex() + 1);
        }
        else
        {
            /* Keep the save and retry: Continue on the slot's old content joins a wrong battle. */
            NetLog("# ERROR: main menu: the host's save could not be written to the slot %S (open error %lu): retry in 3 s", guestSlotPath, (unsigned long)openError);
            slotRetryAt = now + 3000;
        }
        if (ok)
        {
            free(nextSave);
            nextSave = NULL;
        }
    }
    /* Game start of a guest whose loader put the host's save into its slot: Continue on that slot by itself, as for
     * the next battles (the menu's update, not its entry: LoadingGame there gave a black screen, EXE_NOTES). */
    static int startContinued;
    if (loaderSlot && !startContinued && !worldTick && flag && base[flag] && now - menuSince > 300)
    {
        startContinued = 1;
        continueAt = now + 200;
        NetLog(me == 1 ? "# main menu: game start of the host: Continue on its shared slot %d by itself"
                       : "# main menu: game start with the host's save in slot %d: Continue by itself", ContinueSlot() + 1);
    }
    if (continueAt && inputBlockUntil < continueAt + 500) inputBlockUntil = continueAt + 500;
    /* A rejoin of the dll's own (desync, stuck, the host's checkpoint): the player's Continue before the host's new save
     * is in the slot loaded the slot's old one — the guest then replayed the host's log onto an old battle, its
     * corrections "killed" enemies and it gave up (2026-11-29, laptop test 11). Input waits for the dll's Continue
     * (90 s at most: then the slot's save, as the ERROR line in NetIdle says). */
    /* A map rejoin (map digest DIFF) too: the player's Continue loaded the slot's old save (2026-12-07). */
    if (me == 2 && live && !userLeft && !hostMenuWait && rejoinAskedAt && now - rejoinAskedAt < 90000) inputBlockUntil = now + 500;
    if (continueAt && now >= continueAt)
    {
        continueAt = 0;
        unsigned char *m = (unsigned char *)menu;
        int slot = ContinueSlot();
        DWORD set = ExeRva(RVA_SetProfile), go = ExeRva(RVA_LoadingGame);
        if (slot < 0 || !set || !go) NetLog("# ERROR: main menu: no slot / game addresses for Continue: Continue by hand");
        else if (m[0xa0] || m[0xa2]) NetLog("# main menu: a game is loading already");
        else
        {
            ((SetProfile_t)(base + set))(slot);
            NetLog(((LoadingGame_t)(base + go))(menu) ? (me == 1 ? "# main menu: Continue on slot %d" : rejoinBattle ? "# main menu: Continue on slot %d (the host's battle)" : "# main menu: Continue on slot %d (the host's map)")
                                                      : "# ERROR: main menu: slot %d can't be loaded: Continue by hand", slot + 1);
        }
    }
    return r;
}

/* Steam's "Join game" / an invite accepted while this game runs: the network game is set up at game start, so the game
 * starts again through Steam with "+connect_lobby <id>" (SteamNetLaunchLobby) — only outside a battle, never while
 * hosting. */
static void SteamJoinWatch(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (now - last < 250) return;
    last = now;
    unsigned long long lobby = SteamNetJoinRequest();
    if (!lobby) return;
    if (me == 1) { NetLog("# Steam: a join request (lobby %llu) while hosting: ignored", lobby); return; }
    if (worldTick && now - worldTick < 5000) { NetLog("# Steam: a join request (lobby %llu) during a battle: ignored, leave the battle and join again", lobby); return; }
    wchar_t cmd[400];
    _snwprintf(cmd, 400, L"cmd.exe /c ping -n 4 127.0.0.1 >nul & start \"\" \"steam://run/2396240//+connect_lobby %llu/\"", lobby);
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) { NetLog("# ERROR: Steam: the game could not be started again to join"); return; }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    NetLog("# Steam: joining lobby %llu: the game starts again", lobby);
    ExitProcess(0);
}

static int loaderSave;   /* guest: the loader put the host's save into the slot before the game started (session "from") */

#ifndef SWH2COOP_SRC
#define SWH2COOP_SRC "unknown"
#endif
/* Steam guest (no loader, so no loader check): the host's lobby data "info" has "dll=src:<id>" of its Coop dll;
 * another id = another version of the mod: logged, and the game's popup in the battle (Notify "version"). */
static void SteamVersionCheck(void)
{
    static int done, popupDue;
    static ULONGLONG inBattleSince;
    if (popupDue)
    {
        /* The popup shows only for an event that comes after the battle's first status read (coop.lua netEvent). */
        ULONGLONG now = GetTickCount64();
        if (!battleTick || now - battleTick > 1000) { inBattleSince = 0; return; }
        if (!inBattleSince) inBattleSince = now;
        if (now - inBattleSince > 5000) { popupDue = 0; Notify("version", 0); }
        return;
    }
    if (done || steamMode != 2) return;
    const char *info = SteamNetLobbyInfo(), *p = strstr(info, "dll=src:");
    if (!info[0]) return;
    done = 1;
    char host[40] = "";
    if (p) sscanf(p + 8, "%39s", host);
    if (!host[0]) { NetLog("# Steam: the host's lobby has no dll id (%.80s): versions not compared", info); return; }
    if (strcmp(host, SWH2COOP_SRC) == 0) { NetLog("# Steam: same Coop dll as the host's (src %s)", host); return; }
    NetLog("# ERROR: Steam: the host's Coop dll is another version (src %s, this one %s): the battle may go differently", host, SWH2COOP_SRC);
    popupDue = 1;
}

/* Where this game is: "menu" (main menu), "map" (world map), "battle" (a combat mission runs), "base" (bar, submarine,
 * shop: no combat), "loading" (between them). */
static const char *Place(void)
{
    ULONGLONG now = GetTickCount64();
    if (menuSince) return "menu";
    if (gameTick && now - gameTick < 1000 && gameLevel >= 2) return "map";
    if (battleTick && now - battleTick < 2000) return combatScene == 1 && !soloScene ? "battle" : "base";
    /* soloScene = the guest's own bar / submarine / shop (its map is caught above): combatScene stays -1 there */
    if (sceneTick && now - sceneTick < 2000 && (combatScene == 0 || soloScene)) return "base";
    return "loading";
}

/* Host: its own place changes and a guest that stays somewhere else (in the net log: "the guest stays behind when the
 * host moves on" had no trace of where each one was - play test 2026-12-06). Guest words catchup/desync = battle,
 * rejoin = menu; "loading" on either side is not apart. */
#define APART_MS 10000
static void PlaceApartWatch(const char *place, int connected, ULONGLONG now)
{
    static char last[16];
    static ULONGLONG apartSince;
    static int told;
    const char *g = guestState;
    if (!strcmp(g, "catchup") || !strcmp(g, "desync")) g = "battle";
    else if (!strcmp(g, "rejoin")) g = "menu";
    if (strcmp(place, last) != 0)
    {
        NetLog("# host place: %s (the guest: %s)", place, guestState[0] ? guestState : "-");
        strncpy(last, place, sizeof last - 1);
    }
    int apart = connected && g[0] && strcmp(place, "loading") && strcmp(g, "loading") && strcmp(place, g);
    if (!apart)
    {
        if (told) NetLog("# host and guest are in the same place again (%s) after %llu s apart", place, (now - apartSince) / 1000);
        apartSince = 0;
        told = 0;
        return;
    }
    if (!apartSince) apartSince = now;
    if (!told && now - apartSince >= APART_MS)
    {
        told = 1;
        NetLog("# apart: host %s, guest %s for %d s (the guest doesn't follow)", place, guestState, APART_MS / 1000);
    }
}

/* Host: "hplace <Place()>" in the log stream on change and every 15 s (a guest that connects later gets it), for the
 * guest's partner status (FollowRead). */
static void HostPlaceLine(const char *place, ULONGLONG now)
{
    static char sent[16];
    static ULONGLONG sentAt;
    if (!strcmp(place, sent) && now - sentAt < 15000) return;
    NetLog("hplace %s", place);
    strncpy(sent, place, sizeof sent - 1);
    sentAt = now;
}

/* Twice a second: the host's answer to a loader's "getstatus" (NetPlayForm shows it while the address is typed); the
 * guest's state for the host ("gstate", the host's HUD and log: before, the host saw nothing of a guest stuck in its
 * menu — 2026-11-29, a friend's game), sent when it changes and after every reconnect. */
static void StateWatch(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (now - last < 500) return;
    last = now;
    if (me == 1)
    {
        char text[200];
        int st = NetTcpState();
        const char *guestWord = st != NET_TCP_CONNECTED ? "none" : guestIn && !guestAway ? "in" : "on";
        _snprintf(text, sizeof text - 1, "place=%s guest=%s mission=%s name=%s", Place(), guestWord,
                  combatScene == 1 && combatScript[0] ? combatScript : "-", hostName[0] ? hostName : "-");
        text[sizeof text - 1] = 0;
        for (char *c = text; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
        NetTcpSetStatus(text);
        static int seenSeq;
        char gs[64];
        int seq = NetTcpGuestState(gs, sizeof gs);
        if (seq != seenSeq)
        {
            seenSeq = seq;
            if (strcmp(gs, guestState) != 0) NetLog("# the guest's game: %s", gs);
            if (!strcmp(gs, "map") && strcmp(guestState, "map")) enemyResync = 1;
            strncpy(guestState, gs, sizeof guestState - 1);
        }
        PlaceApartWatch(Place(), st == NET_TCP_CONNECTED, now);
        HostPlaceLine(Place(), now);
        return;
    }
    if (me != 2) return;
    /* Connection trouble, told once per spell (the host gets it when the connection is back). */
    int err = 0, fails = NetTcpConnectFails(&err);
    static int toldFails;
    if (fails >= 6 && toldFails < 6) NetLog("# net: can't reach the host at %ls (%d tries, socket error %d): trying again every half second", hostInfo, fails, err);
    if (fails >= 120 && toldFails < 120) NetLog("# net: still no host at %ls after %d tries (socket error %d)", hostInfo, fails, err);
    toldFails = fails;
    const char *place = Place();
    char word[64];
    if (!strcmp(place, "battle")) strcpy(word, gaveUp ? "desync" : scriptLen - scriptPos > 6 ? "catchup" : "battle");
    else if (!strcmp(place, "menu")) strcpy(word, rejoinPending || continueAt || (rejoinAskedAt && now - rejoinAskedAt < 90000) ? "rejoin" : "menu");
    else strcpy(word, place);
    static char sent[64];
    static int sentFor = -1;
    if (NetTcpState() != NET_TCP_CONNECTED) return;
    if (strcmp(word, sent) == 0 && sentFor == NetTcpReconnects()) return;
    char line[96];
    sprintf(line, "gstate %s", word);
    if (!NetTcpSend(line)) return;
    if (strcmp(word, sent) != 0) NetLog("# guest state: %s", word);
    strcpy(sent, word);
    sentFor = NetTcpReconnects();
}

#pragma comment(lib, "user32.lib")
/* Guest: a message for its player that doesn't wait for ever (a full-screen game may hide it), then the game closes. */
static DWORD WINAPI ByeBox(LPVOID text)
{
    MessageBoxW(NULL, (const wchar_t *)text, L"NE Co-op", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
    return 0;
}

static void GuestBye(const wchar_t *text)
{
    HANDLE t = CreateThread(NULL, 0, ByeBox, (LPVOID)text, 0, NULL);
    if (t) { WaitForSingleObject(t, 12000); CloseHandle(t); }
    ExitProcess(0);
}

/* Guest: never left standing in the main menu (2026-11-29, the user: "keep trying to reach the host; if the host
 * ended the session and closed its game, just close the game"). Connecting is tried again all the time (nettcp.c);
 * here: the host's game started again (it answered a resume with "newlog": this guest's battle is gone) = this game
 * starts again as a new guest of the same address (the save comes in the menu, as for a Steam join); no word from the
 * host's game for 3 minutes (5 without one ever) = it is closed: so is this one. */
static void GuestHostWatch(void)
{
    static ULONGLONG last, startedAt;
    ULONGLONG now = GetTickCount64();
    if (!startedAt) startedAt = now;
    if (now - last < 1000) return;
    last = now;
    if (NetTcpHostRestarted())
    {
        NetLog("# the host's game started again (its log is a new one): this game starts again and joins it anew");
        if (steamMode == 2)
            GuestBye(L"The host's game was started again, so this network game is over.\n\nJoin the host again from the Steam friends list (Join game).");
        wchar_t dir[MAX_PATH], path[MAX_PATH], exe[MAX_PATH];
        wcscpy(dir, outPath);
        wchar_t *slash = wcsrchr(dir, L'\\');
        if (slash) *slash = 0;
        _snwprintf(path, MAX_PATH, L"%s\\swh2_net_session.txt", dir);
        FILE *f = _wfopen(path, L"w");
        if (f)
        {
            char slot[MAX_PATH * 3] = "";
            WideCharToMultiByte(CP_UTF8, 0, guestSlotPath, -1, slot, sizeof slot, NULL, NULL);
            fprintf(f, "join %ls\n", hostInfo);
            if (slot[0]) fprintf(f, "guestslot %s\n", slot);
            if (myName[0]) fprintf(f, "name %s\n", myName);
            fclose(f);
        }
        STARTUPINFOW si = { sizeof si };
        PROCESS_INFORMATION pi;
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wcscpy(path, exe);
        slash = wcsrchr(path, L'\\');
        if (slash) *slash = 0;
        if (f && CreateProcessW(exe, NULL, NULL, NULL, FALSE, 0, NULL, path, &si, &pi))
        {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            NetLog("# restarting the game");
            ExitProcess(0);
        }
        GuestBye(L"The host's game was started again, so this network game is over.\n\nJoin again from the loader (Network game → Start the game).");
    }
    ULONGLONG heard = NetTcpHostHeard(), since = heard ? heard : startedAt, limit = heard ? 180000 : 300000;
    /* heard is read after now (its own GetTickCount64, or the TCP thread's stamp): a tick later made the unsigned
     * now - since wrap = "no word for 18446744073709551 s" and closed a live game */
    if (since > now) since = now;
    static int warned;
    if (now - since > limit / 2 && !warned) { warned = 1; NetLog("# no word from the host's game for %llu s: it closes in %llu s more if the host stays gone", (now - since) / 1000, (limit - (now - since)) / 1000); }
    if (now - since < limit / 2) warned = 0;
    if (now - since > limit)
    {
        NetLog("# no word from the host's game for %llu s: the host has closed it — this game closes too", (now - since) / 1000);
        GuestBye(L"The host's game is gone (no answer for 3 minutes): the network game is over, the game closes.\n\nPlay again: the host starts from their loader, then you join (Network game → Start the game).");
    }
}

static void CampaignWatch(void);
static void HeartbeatWatch(void);
static void CampaignStore(const char *data, int len);

void NetIdle(void)
{
    MenuInfo();   /* before the main menu is built too: its labels read the texts then */
    if (me) { StateWatch(); GuestLogFlush(); GhostTick(); UiTick(); }
    if (me == 2 && live) GuestHostWatch();
    CampaignWatch();
    HeartbeatWatch();
    if (me != 1 && SteamNetAvailable()) SteamJoinWatch();
    if (me == 2) SteamVersionCheck();
    if (me != 2 || !live || !guestSlotPath[0]) return;
    static ULONGLONG last, lastFetch;
    static int wasInBattle;
    ULONGLONG now = GetTickCount64();
    if (now - last < 500) return;
    last = now;
    static int idleLogged;
    if (battleTick && now - battleTick < 3000) { wasInBattle = 1; idleLogged = 0; return; }
    /* Out of a battle (the world map has no tactics world: WatchOther doesn't run there): the host's game gone (it quit)
     * = the main menu, which says the connection is lost; the host's next battle is joined from there when it is back.
     * Before, the guest went on alone on its map, told nothing (2026-11-29, laptop test 11). */
    static ULONGLONG lostAt;
    static int lostTold, wasConnected;   /* not wasInBattle: a guest that joined on the map stood there for ever (2026-12-06) */
    if (NetTcpState() == NET_TCP_CONNECTED) { lostAt = 0; lostTold = 0; wasConnected = 1; }
    else if (wasConnected && !lostTold)
    {
        if (!lostAt) lostAt = now;
        if (now - lostAt > 15000)
        {
            lostTold = 1;
            NetLog("# no connection to the host for 15 s out of a battle: to the main menu (it shows the connection; the host's next battle joins by itself)");
            if (!menuSince) NetQuitToMenu();   /* not in the menu already */
        }
    }
    /* Before the first battle the loader put the save there already — unless the game came from Steam's "Join game". */
    /* A rejoin (map digest DIFF) before any battle needs the fetch too: it skipped it and the player's Continue loaded
     * the slot's old save (2026-12-07). */
    if ((!wasInBattle && loaderSave && !rejoinAskedAt) || rejoinPending || mapJoinPending || mapJoin) return;   /* mapJoin: entering the host's mission from the map */
    if (!idleLogged) { idleLogged = 1; NetLog("# guest: out of the battle: asking the host for its save every 3 s"); }
    char *data;
    int len, ends, battle;
    long long from;
    int took = NetTcpFetchTake(&data, &len, &from, &ends, &battle);
    static long long loggedFrom = -2;
    if (took == -1 && loggedFrom != -1) { loggedFrom = -1; NetLog("# guest: the host's save could not be fetched (%s)", NetTcpFetchError()); }
    if (took == 1)
    {
        hostSaveSeen = 1;
        CampaignStore(data, len);
        long long seen = NetTcpBase() + scriptOffset;   /* host log bytes this guest has played */
        if (from != loggedFrom)
        {
            loggedFrom = from;
            NetLog("# guest: the host's save: %d bytes, host log byte %lld, %s (this guest played to %lld)", len, from, battle ? "battle" : "map", seen);
        }
        /* A rejoin takes the first save after what it had read even when the host didn't call it a battle save (its
         * combat flag was wrong with an old mission script: the guest stayed in the main menu, laptop test 10). */
        if ((battle || (needFrom && from >= needFrom)) && from > nextFrom && from >= needFrom && (from > seen || leftMid))
        {
            needFrom = 0;
            free(nextSave);
            nextSave = data;
            nextSaveLen = len;
            nextFrom = from;
            nextEnds = ends;
            nextBattle = battle;
            if (leftMid) NetLog("# the host's save from its battle (host log byte %lld): Continue joins it", from);
            else
            {
                NetLog("# the host is %s (its save at host log byte %lld): to the main menu, Continue joins it", battle ? "in its next battle" : "on the map", from);
                if (!menuSince) NetQuitToMenu();
            }
        }
        else free(data);
    }
    if (now - lastFetch >= 3000) { lastFetch = now; NetTcpFetchStart(); }
    static ULONGLONG toldNoSave;
    if (rejoinAskedAt && now - rejoinAskedAt > 90000 && toldNoSave != rejoinAskedAt)
    {
        toldNoSave = rejoinAskedAt;
        NetLog("# ERROR: rejoin: no new save of the host's battle after 90 s (the host plays the crew meanwhile); Continue joins from the last one");
    }
}

/* Cosmetic RNG (2026-11-28). The game has one RNG; particles, sounds, music and the HUD draw from it inside the world
 * steps too, as often as the screen / camera / audio of that PC asks — the host's and the guest's games drew different
 * numbers of times while a shot flew, and the gameplay draws after them (crit rolls, damagesimulator 0x3e89c0) got
 * different values: the guest's shot hit, the host's missed. Found with a guard page on the RNG state (writers per world
 * step, host vs guest): particles 0x797a00/0x7a0530/0x7934d0..., sound 0x6f46b0 (audiocues) / 0x80c0a0 (oalsoundplayer),
 * HUD 0x61..., entity effects 0x122800. Their loads of the RNG pointer ("mov reg, [rip + -> 0xea1b98]") are
 * pointed at a cell of ours that holds a second RNG state; gameplay keeps the game's. Netplay sessions only.
 * The two of the animation simulator (0x564bc0: random start point of an animation; 0x563630: seed of a new
 * animation component) were cosmetic too until the poses turned out to decide hits: they get a third state (animRng). */
static const DWORD cosmeticSites[] = {
    0x122ade, 0x3fb275, 0x615842, 0x615cdf, 0x617e96, 0x61a8df, 0x61e89e, 0x6f4a3c, 0x6f4b0c,
    0x793503, 0x7974c7, 0x79753f, 0x7975aa, 0x797660, 0x79766e, 0x797748, 0x797b75, 0x798151, 0x7a0564, 0x80c24b };
/* The animation simulator's two (animRng, RngMark): a third RNG state in the same cell. */
static const DWORD animSites[] = { 0x563700, 0x56529d };
