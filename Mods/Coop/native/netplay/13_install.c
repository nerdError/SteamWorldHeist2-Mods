/* Cosmetic RNG redirect, co-op slot mark in the menu, inline hooks, session/mode files, NetInstall (all hooks). Part of netplay.c (included in order). */
/* Points the RNG pointer load at steamRva ("mov reg, [rip + -> RVA_RngPtr]") at slot (within +-2 GB of the code). */
static int RedirectRng(DWORD steamRva, DWORD rngRva, unsigned char *slot)
{
    DWORD rva = ExeRva(steamRva);
    if (!rva) return 0;
    unsigned char *at = (unsigned char *)base + rva;
    if (!((at[0] == 0x48 || at[0] == 0x4c) && at[1] == 0x8b && (at[2] & 0xc7) == 0x05)) return 0;
    LONGLONG target = (LONGLONG)(rva + 7) + *(int *)(at + 3);
    if (target != (LONGLONG)rngRva) return 0;
    LONGLONG disp = (LONGLONG)(slot - (at + 7));
    if (disp < INT_MIN || disp > INT_MAX) return 0;
    DWORD old;
    if (!VirtualProtect(at + 3, 4, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *(int *)(at + 3) = (int)disp;
    VirtualProtect(at + 3, 4, old, &old);
    return 1;
}

static void CosmeticRng(void)
{
    DWORD rngRva = ExeRva(RVA_RngPtr);
    if (!rngRva) return;
    unsigned char *cell = NULL;
    /* within +-2 GB of the code: rip-relative */
    for (ULONG_PTR a = ((ULONG_PTR)base - 0x10000) & ~(ULONG_PTR)0xffff; a > (ULONG_PTR)base - 0x70000000 && !cell; a -= 0x10000)
        cell = (unsigned char *)VirtualAlloc((void *)a, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!cell) { NetLog("# ERROR: cosmetic RNG: no memory near the exe"); return; }
    unsigned *state = (unsigned *)(cell + 16), *game = Rng();
    state[0] = game ? game[0] ^ 0x5bd1e995u : 0x12345678u;
    state[1] = game ? game[1] ^ 0x1b873593u : 0x9abcdef0u;
    if (!state[0]) state[0] = 1;
    if (!state[1]) state[1] = 1;
    *(unsigned **)cell = state;
    unsigned *anim = (unsigned *)(cell + 0x110);
    anim[0] = state[0] ^ 0x2545f491u;
    anim[1] = state[1] ^ 0x9e3779b9u;
    *(unsigned **)(cell + 0x100) = anim;
    int done = 0, n = (int)(sizeof cosmeticSites / sizeof cosmeticSites[0]);
    for (int i = 0; i < n; i++) done += RedirectRng(cosmeticSites[i], rngRva, cell);
    int animDone = 0, animN = (int)(sizeof animSites / sizeof animSites[0]);
    for (int i = 0; i < animN; i++) animDone += RedirectRng(animSites[i], rngRva, cell + 0x100);
    if (animDone == animN) animRng = anim;   /* else: the ones redirected draw from it unsynced, as cosmetics */
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    NetLog(done == n ? "# cosmetic RNG: %d of %d places (particles, sound, HUD) draw from their own RNG" : "# ERROR: cosmetic RNG: only %d of %d places", done, n);
    NetLog(animDone == animN ? "# animation RNG: %d of %d places, set with the world RNG" : "# ERROR: animation RNG: only %d of %d places", animDone, animN);
}

/* Inline hook: the first n bytes of the function (whole instructions, position-independent, n >= 14) are checked,
 * copied into a trampoline that jumps back, and replaced by jmp [rip+0] <hook>. steamRva: see ExeRva. */
/* ---- main menu: the co-op slot (2026-11-28) ----
 * The slot buttons (UI/ui.me template main_menu_profile_slot) are filled by 0x5f1610(menu, ProfileSlot *slot, int i)
 * (the tail of 0x5f12d0, which makes the button): the button = [[menu + 0x40] + 0x3c8][i] (16-byte entries, widget
 * first), its label "name" (child 0x7536b0, __RTDynamicCast 0xa08489 Widget 0xe6cd90 -> Label 0xe6cdb8) gets the
 * header "<captain> - <place>" through Label::SetText 0x747ff0(label, string_view *) (current text: std::string at
 * [label + 0x570] + 0x28); slot state [slot] 0 = empty. The guest's dll notes the slot the host's save went into and
 * the host's nick, the host the slot it shares and the guest's nick (swh2_coop_slot.txt "<slot index> <nick>"), and the
 * hook makes the header "Co-op: <nick>" (ASCII: the menu font) in every start of the game. Seen on the Steam copy
 * 2026-11-28 (slot list after Start). What the slot did goes to swh2_coop_slot.txt.log. */
#define RVA_SlotFill 0x5f1610
#define RVA_LabelSetText 0x747ff0
#define RVA_DynCast 0xa08489
#define RVA_RttiWidget 0xe6cd90
#define RVA_RttiLabel 0xe6cdb8
typedef void (*SlotFill_t)(void *menu, void *slot, int index);
typedef void *(*DynCast_t)(void *p, long delta, void *src, void *dst, int ref);
typedef void (*LabelSetText_t)(void *label, View *text);
static SlotFill_t realSlotFill;
static wchar_t coopSlotPath[MAX_PATH];

/* The co-op slot of this game and the other player's nick: the guest's = where the host's save went; the host's = the
 * slot whose save it shares (session "save" line), marked once a guest said hello. */
static void WriteCoopSlot(void)
{
    int slot = me == 2 ? GuestSlotIndex() : me == 1 ? hostSlotIndex : -1;
    const char *nick = me == 2 ? hostName : guestName;
    if (slot < 0 || !coopSlotPath[0]) return;
    FILE *f = _wfopen(coopSlotPath, L"wb");
    if (!f) return;
    fprintf(f, "%d %s\n", slot, nick[0] ? nick : "?");
    fclose(f);
}

/* What the slot mark did, once per slot and start of the game (it is in the main menu, where no net log runs). */
static void SlotLog(const char *fmt, ...)
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%s.log", coopSlotPath);
    FILE *f = _wfopen(path, L"a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static void HookSlotFill(void *menu, void *slot, int index)
{
    realSlotFill(menu, slot, index);
    char line[160] = "", nick[96] = "";
    int at = -1;
    FILE *f = _wfopen(coopSlotPath, L"rb");
    if (f) { if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); }
    if (sscanf(line, "%d %95[^\r\n]", &at, nick) != 2 || at != index) return;
    static int logged[16];
    int log = index >= 0 && index < 16 && !logged[index]++;
    DWORD find = ExeRva(RVA_FindChild), cast = ExeRva(RVA_DynCast), set = ExeRva(RVA_LabelSetText),
          rw = ExeRva(RVA_RttiWidget), rl = ExeRva(RVA_RttiLabel);
    if (!find || !cast || !set || !rw || !rl) { if (log) SlotLog("slot %d: an address is not mapped", index); return; }
    __try
    {
        if (*(int *)slot == 0) { if (log) SlotLog("slot %d: empty", index); return; }
        char *list = *(char **)((char *)menu + 0x40);
        char *first = *(char **)(list + 0x3c8), *last = *(char **)(list + 0x3d0);
        if (index < 0 || index >= (last - first) / 16) { if (log) SlotLog("slot %d: no button (%lld)", index, (long long)((last - first) / 16)); return; }
        void *button = *(void **)(first + index * 16);
        __declspec(align(16)) View v = { "name", 4 };
        void *child = button ? ((FindChild_t)(base + find))(button, &v) : NULL;
        char *label = child ? (char *)((DynCast_t)(base + cast))(child, 0, base + rw, base + rl, 0) : NULL;
        if (!label) { if (log) SlotLog("slot %d: no name label (button %p, child %p)", index, button, child); return; }
        /* "Co-op: <nick>" in place of "Game N" (the button is narrow: a longer text is cut; the slot's place in the
         * list still says which one). */
        static char out[64];
        _snprintf(out, sizeof out - 1, "Co-op: %.16s", nick);
        out[sizeof out - 1] = 0;
        v.p = out;
        v.n = strlen(out);
        ((LabelSetText_t)(base + set))(label, &v);
        if (log) SlotLog("slot %d: marked \"%.200s\"", index, out);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { SlotLog("slot %d: exception", index); }
}

static void *InlineHook(DWORD steamRva, const unsigned char *expected, int n, void *hook)
{
    DWORD rva = ExeRva(steamRva);
    if (!rva) return NULL;
    unsigned char *target = (unsigned char *)base + rva;
    if (n < 14 || memcmp(target, expected, n) != 0) return NULL;
    unsigned char *tramp = (unsigned char *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return NULL;
    memcpy(tramp, target, n);
    tramp[n] = 0xff; tramp[n + 1] = 0x25; memset(tramp + n + 2, 0, 4);
    *(void **)(tramp + n + 6) = target + n;
    DWORD old;
    if (!VirtualProtect(target, n, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    unsigned char patch[32];
    memset(patch, 0x90, sizeof patch);
    patch[0] = 0xff; patch[1] = 0x25; memset(patch + 2, 0, 4);
    *(void **)(patch + 6) = hook;
    memcpy(target, patch, n);
    VirtualProtect(target, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, n);
    return tramp;
}

/* The Coop exe patch marks the loader section when the netTest setting is on: ".coop" + 0x60 = "NET1". */
static int Enabled(void)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (memcmp(s->Name, ".coop", 6) == 0 && s->Misc.VirtualSize >= 0x64)
            return memcmp(base + s->VirtualAddress + 0x60, "NET1", 4) == 0;
    return 0;
}

/* "from <log bytes> <turn ends> <battle|map>": the guest's save is the host's from that point of its log. */
static void SetFrom(const char *text)
{
    long long offset = 0;
    int ends = 0;
    char where[16] = "battle";
    if (sscanf(text, "%lld %d %15s", &offset, &ends, where) < 1 || offset <= 0) return;
    loaderSave = 1;
    NetTcpSetFrom(offset);
    endsArrived = ends;   /* the host counts turn ends from its game start */
    /* map: a save from between missions — the guest enters the next mission with the host (it waits for its scene). */
    joinedMid = strcmp(where, "map") != 0;
}

/* "save <path>" (UTF-8): the save file the host gives a guest's loader. */
static wchar_t hostSavePath[MAX_PATH];   /* host: the shared slot file (14_campaign.c) */
static void CampaignStart(void);
static void ProbeInstall(const wchar_t *dir);
static void ProbeHooks(void);
static void MapInstall(void);
static void SetSharedSave(const char *utf8)
{
    wchar_t path[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, path, MAX_PATH)) return;
    NetTcpSetSave(path);
    wcscpy(hostSavePath, path);
    const wchar_t *p = wcsstr(path, L"savegame_");
    if (!p || swscanf(p + 9, L"%d", &hostSlotIndex) != 1) hostSlotIndex = -1;
}

/* A network game started from the loader (NE Co-op → Network game…, NetSession.cs): swh2_net_session.txt
 *   host [address:]port | join address:port
 *   name <nickname>
 *   save <path of the host's save slot file>   (host: what the guest's loader fetches, nettcp.c "getsave")
 *   info <text>                                (host: game data + mods fingerprint for the guest's loader, "getinfo")
 * read once and renamed to swh2_net_session.used.txt, so the next start of the game is single-player. Gives the same
 * words as a test control file: host = "record host <port>", join = "replay connect <address:port>". */
static int steamMode;                    /* session "steam host" (1) / "steam join <lobby|user id>" (2) */
static unsigned long long steamId;
static char sessionInfo[1024];
#define STEAM_GUEST_PORT 27016           /* the guest's local end of the Steam pipe (steamnet.c) */

/* The guest's slot when no loader said ("slot" line): swh2_coop_profile.txt "guestslot=N" (0-based, default the
 * last of 3) in the most recently saved Steam account's Save000 (GOG: <data>\Save000). */
static void DefaultGuestSlot(const wchar_t *dir)
{
    int slot = 2;
    wchar_t path[MAX_PATH], best[MAX_PATH] = L"";
    _snwprintf(path, MAX_PATH, L"%s\\swh2_coop_profile.txt", dir);
    FILE *f = _wfopen(path, L"r");
    if (f)
    {
        char line[256];
        while (fgets(line, sizeof line, f)) if (strncmp(line, "guestslot=", 10) == 0) slot = atoi(line + 10);
        fclose(f);
    }
    if (slot < 0 || slot > 99) slot = 2;
    FILETIME newest = {0};
    WIN32_FIND_DATAW fd;
    _snwprintf(path, MAX_PATH, L"%s\\*", dir);
    HANDLE h = FindFirstFileW(path, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !iswdigit(fd.cFileName[0])) continue;
            WIN32_FILE_ATTRIBUTE_DATA a;
            _snwprintf(path, MAX_PATH, L"%s\\%s\\Save000", dir, fd.cFileName);
            if (GetFileAttributesExW(path, GetFileExInfoStandard, &a) && CompareFileTime(&a.ftLastWriteTime, &newest) > 0)
            {
                newest = a.ftLastWriteTime;
                wcscpy(best, path);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!best[0]) _snwprintf(best, MAX_PATH, L"%s\\Save000", dir);
    _snwprintf(guestSlotPath, MAX_PATH, L"%s\\savegame_%03d.dat", best, slot);
}

/* No session file, but Steam started the game with "+connect_lobby <id>" (the host's "Join game" in the friends list,
 * an invite): a guest session through Steam, the nickname from the loader's profile. */
static int SteamLaunchSession(const wchar_t *dir, char *word, char *net, char *arg)
{
    unsigned long long lobby = SteamNetLaunchLobby();
    if (!lobby) return 0;
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%s\\swh2_coop_profile.txt", dir);
    FILE *f = _wfopen(path, L"r");
    if (f)
    {
        char line[256];
        while (fgets(line, sizeof line, f))
        {
            line[strcspn(line, "\r\n")] = 0;
            if (strncmp(line, "name=", 5) == 0 && line[5]) SetName(myName, line + 5);
        }
        fclose(f);
    }
    if (!myName[0] && SteamNetPersona()[0]) SetName(myName, SteamNetPersona());   /* never opened the loader's window */
    steamMode = 2;
    steamId = lobby;
    strcpy(word, "replay");
    strcpy(net, "connect");
    sprintf(arg, "127.0.0.1:%d", STEAM_GUEST_PORT);
    return 1;
}

static int ReadSession(const wchar_t *dir, char *word, char *net, char *arg)
{
    wchar_t path[MAX_PATH], used[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%s\\swh2_net_session.txt", dir);
    _snwprintf(used, MAX_PATH, L"%s\\swh2_net_session.used.txt", dir);
    FILE *f = _wfopen(path, L"r");
    if (!f) return 0;
    char line[MAX_PATH * 3 + 16], what[16], value[128];
    int ok = 0;
    while (fgets(line, sizeof line, f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "name ", 5) == 0) { SetName(myName, line + 5); continue; }
        if (strncmp(line, "save ", 5) == 0) { SetSharedSave(line + 5); continue; }
        if (strncmp(line, "info ", 5) == 0) { NetTcpSetInfo(line + 5); strncpy(sessionInfo, line + 5, sizeof sessionInfo - 1); continue; }
        if (strncmp(line, "from ", 5) == 0) { SetFrom(line + 5); continue; }
        if (strncmp(line, "slot ", 5) == 0) { MultiByteToWideChar(CP_UTF8, 0, line + 5, -1, guestSlotPath, MAX_PATH); loaderSlot = 1; inputBlockUntil = GetTickCount64() + 40000; continue; }
        /* guest started again by its dll (GuestRestart): the slot the host's saves go into, nothing loaded at start */
        if (strncmp(line, "guestslot ", 10) == 0) { MultiByteToWideChar(CP_UTF8, 0, line + 10, -1, guestSlotPath, MAX_PATH); continue; }
        /* host: Continue on its shared slot ("save" line) by itself, as a guest does on its slot */
        if (strcmp(line, "continue") == 0) { loaderSlot = 1; inputBlockUntil = GetTickCount64() + 40000; continue; }
        if (strcmp(line, "steam host") == 0) { steamMode = 1; continue; }
        if (strncmp(line, "steam join ", 11) == 0) { steamMode = 2; steamId = _strtoui64(line + 11, NULL, 10); continue; }
        if (sscanf(line, "%15s %127s", what, value) != 2) continue;
        if (_stricmp(what, "host") == 0) { strcpy(word, "record"); strcpy(net, "host"); strcpy(arg, value); ok = 1; }
        if (_stricmp(what, "join") == 0) { strcpy(word, "replay"); strcpy(net, "connect"); strcpy(arg, value); ok = 1; }
    }
    fclose(f);
    MoveFileExW(path, used, MOVEFILE_REPLACE_EXISTING);
    return ok;
}

static void NetInstallHooks(char *exeBase, const wchar_t *dir);

void NetInstall(char *exeBase, const wchar_t *dir)
{
    NetInstallHooks(exeBase, dir);
    ProbeHooks();   /* last: feature hooks win over a probe on the same function */
}

static void NetInstallHooks(char *exeBase, const wchar_t *dir)
{
    static const unsigned char requestAction[] = { 0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x8d,0xac,0x24,0xd0,0xfe,0xff,0xff };
    static const unsigned char simUpdate[] = { 0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xac,0x24,0xd0,0xfd,0xff,0xff };
    static const unsigned char factionDone[] = { 0x40,0x53,0x55,0x41,0x57,0x48,0x83,0xec,0x30,0x48,0x8b,0x51,0x18,0x45,0x33,0xff };
    static const unsigned char aiStep[] = { 0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xa8,0x28,0xff,0xff,0xff };
    base = exeBase;
    _snwprintf(modePath, MAX_PATH, L"%s\\swh2_net_mode.txt", dir);
    DeleteFileW(modePath);   /* the mission hook reads it: no file = no state lines */

    /* Always: the world update is the input lock's "tactics running" heartbeat (NetWorldTick). The pump in it only
     * runs with the netplay test on. */
    realSimUpdate = (SimUpdate_t)InlineHook(RVA_SimUpdate, simUpdate, sizeof simUpdate, (void *)HookSimUpdate);
    static const unsigned char popupShow[] = { 0x40,0x55,0x53,0x56,0x57,0x41,0x56,0x48,0x8d,0xac,0x24,0xc0,0xfe,0xff,0xff };
    realPopupShow = (PopupShow_t)InlineHook(RVA_PopupShow, popupShow, sizeof popupShow, (void *)HookPopupShow);
    /* Always too: the co-op slot's mark in the main menu (also in single-player starts). */
    _snwprintf(coopSlotPath, MAX_PATH, L"%s\\swh2_coop_slot.txt", dir);
    static const unsigned char slotFill[] = { 0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xac,0x24,0xe0,0xfc,0xff,0xff };
    realSlotFill = (SlotFill_t)InlineHook(RVA_SlotFill, slotFill, sizeof slotFill, (void *)HookSlotFill);
    if (!realSlotFill) SlotLog("the slot hook did not go in (other bytes at 0x%x)", ExeRva(RVA_SlotFill));
    if (!Enabled()) return;
    ProbeInstall(dir);   /* tests: call probe (15_probe.c), only with swh2_probe.txt */
    MapInstall();        /* world map follow (16_map_probe.c, 18_map_follow.c) */

    wchar_t cfg[MAX_PATH];
    _snwprintf(cfg, MAX_PATH, L"%s\\swh2_net.txt", dir);
    _snwprintf(replayPath, MAX_PATH, L"%s\\swh2_net_replay.log", dir);
    _snwprintf(syncPath, MAX_PATH, L"%s\\swh2_net_sync.txt", dir);
    _snwprintf(syncedPath, MAX_PATH, L"%s\\swh2_net_synced.txt", dir);
    _snwprintf(cutscenePath, MAX_PATH, L"%s\\swh2_net_cutscene.txt", dir);
    DeleteFileW(syncPath);
    DeleteFileW(syncedPath);
    /* swh2_net.txt: "<mode> [host <port> | connect <address>:<port> [play]]" — mode record / replay / autoplay; host:
     * stream the log to a guest and play its commands (record, autoplay); connect: replay live what the host streams
     * (replay); play: test, the guest plays the player's commands of swh2_net_guestplay.log (see "guest play"). */
    int wanted = NET_RECORD, hostPort = 0, guestPort = 0;
    char word[32] = {0}, net[16] = {0}, arg[128] = {0}, extra[16] = {0};
    FILE *f = _wfopen(cfg, L"r");
    if (f)
    {
        char first[256] = "";   /* the first line alone: a later "name" line is not a word of it */
        if (fgets(first, sizeof first, f) && sscanf(first, "%31s %15s %127s %15s", word, net, arg, extra) >= 1 && _stricmp(word, "replay") == 0) wanted = NET_REPLAY;
        if (_stricmp(word, "autoplay") == 0) { wanted = NET_REPLAY; autoplay = 1; }
        char line[MAX_PATH * 3 + 16];   /* test runs: "name <nickname>" / "save <path>" on later lines, as in a session file */
        while (fgets(line, sizeof line, f))
        {
            line[strcspn(line, "\r\n")] = 0;
            if (strncmp(line, "name ", 5) == 0) SetName(myName, line + 5);
            if (strncmp(line, "save ", 5) == 0) SetSharedSave(line + 5);
            if (strncmp(line, "info ", 5) == 0) NetTcpSetInfo(line + 5);
            if (strncmp(line, "from ", 5) == 0) SetFrom(line + 5);
            if (strncmp(line, "slot ", 5) == 0) MultiByteToWideChar(CP_UTF8, 0, line + 5, -1, guestSlotPath, MAX_PATH);
            if (strncmp(line, "drop ", 5) == 0) NetTcpTestDrop(atoi(line + 5) * 1000);   /* test: reconnect */
            /* test stand: Continue on the slot by itself at game start, as a loader's guest (nothing pressed in the menu) */
            if (strcmp(line, "continue") == 0) { loaderSlot = 1; inputBlockUntil = GetTickCount64() + 40000; }
            if (strncmp(line, "own ", 4) == 0) OwnerStage(line + 4);   /* tests: "own <persona> <host|guest>" */
            if (strncmp(line, "gop ", 4) == 0) GopStage(line + 4);   /* tests, guest: an op sent once the map digest is equal (24_gop.c) */
            if (strcmp(line, "aicrew") == 0) aiCrew = 1;   /* tests: the game's AI plays the crew */
        }
        fclose(f);
    }
    else if (!ReadSession(dir, word, net, arg) && !SteamLaunchSession(dir, word, net, arg)) return;   /* single-player, nothing hooked */
    if (steamMode == 2 && !guestSlotPath[0]) DefaultGuestSlot(dir);
    if (_stricmp(word, "replay") == 0) wanted = NET_REPLAY;
    guest = wanted == NET_REPLAY && !autoplay;
    char *bindAddr = "";
    if (_stricmp(net, "host") == 0 && !guest)
    {
        char *colon = strrchr(arg, ':');
        if (colon) { *colon = 0; bindAddr = arg; hostPort = atoi(colon + 1); }
        else hostPort = atoi(arg);
    }
    if (_stricmp(net, "connect") == 0 && guest)
    {
        char *colon = strrchr(arg, ':');
        guestPort = colon ? atoi(colon + 1) : 0;
        if (colon) *colon = 0;
        live = guestPort > 0;
        guestPlay = live && _stricmp(extra, "play") == 0;
        _snwprintf(hostInfo, 160, L"%S:%d", arg, guestPort);
        if (live) { FILE *empty = _wfopen(replayPath, L"wb"); if (empty) fclose(empty); }   /* no old record */
    }
    const wchar_t *runLog = wanted == NET_REPLAY && !autoplay ? L"swh2_net_replayed.log" : L"swh2_net_record.log";
    _snwprintf(outPath, MAX_PATH, L"%s\\%s", dir, runLog);
    NetLogStart(dir);
    NetLogKeep(dir, runLog);   /* the previous run's log -> coop_logs\ */
    DeleteFileW(outPath);
    SYSTEMTIME t;
    GetLocalTime(&t);
    NetLog("# SWH2 netplay %s, %04d-%02d-%02d %02d:%02d:%02d, %s exe", autoplay ? "record (autoplay)" : wanted == NET_REPLAY ? "replay" : "record",
           t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, ExeBuildName());
    DWORD rng = ExeRva(RVA_RngPtr), storage = ExeRva(RVA_ActorStorage), slot = ExeRva(RVA_FactionDoneTypeId),
          ongoing = ExeRva(RVA_IsActionsOngoing);
    if (!rng || !storage || !slot || !ongoing) { NetLog("# ERROR: game addresses not found in this exe"); return; }
    atRngPtr = base + rng;
    atActorStorage = base + storage;
    atFactionDoneTypeId = base + slot;
    atIsActionsOngoing = base + ongoing;
    mode = wanted;
    if (mode == NET_REPLAY) LoadScript();
    if (guestPlay)
    {
        wchar_t playPath[MAX_PATH];
        _snwprintf(playPath, MAX_PATH, L"%s\\swh2_net_guestplay.log", dir);
        LoadGuestPlay(playPath);
    }
    hosting = hostPort > 0;
    me = hosting ? 1 : live ? 2 : 0;
    if (me == 1 && myName[0]) { strcpy(hostName, myName); NetLog("name host %s", hostName); }
    if (me == 2 && myName[0])
    {
        char hello[96];
        strcpy(guestName, myName);
        sprintf(hello, "hello %s", myName);
        NetTcpSetHello(hello);
    }
    if (me == 2)
    {
        glogOn = 1;
        NetLog("# guest log of %s: %s exe, Coop dll src %s, game started %04d-%02d-%02d %02d:%02d:%02d", myName[0] ? myName : "(no nick)",
               ExeBuildName(), SWH2COOP_SRC, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        /* The loader's join steps (NetSession.cs: swh2_coop_join.log) of this start: what happened before the game. */
        wchar_t joinLog[MAX_PATH];
        _snwprintf(joinLog, MAX_PATH, L"%s\\swh2_coop_join.log", dir);
        WIN32_FILE_ATTRIBUTE_DATA fa;
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        if (GetFileAttributesExW(joinLog, GetFileExInfoStandard, &fa))
        {
            ULONGLONG age = (((ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime) - ((ULONGLONG)fa.ftLastWriteTime.dwHighDateTime << 32 | fa.ftLastWriteTime.dwLowDateTime)) / 10000000;
            FILE *jf = age < 1800 ? _wfopen(joinLog, L"r") : NULL;
            char jl[300];
            int n = 0;
            while (jf && fgets(jl, sizeof jl, jf) && n++ < 200)
            {
                jl[strcspn(jl, "\r\n")] = 0;
                NetLog("# loader: %s", jl);
            }
            if (jf) fclose(jf);
        }
    }
    if (me == 1)
    {
        /* The guest's own log, sent as it plays (GuestLogPush): the previous games' go to coop_logs\. */
        wchar_t guestLog[MAX_PATH];
        _snwprintf(guestLog, MAX_PATH, L"%s\\swh2_net_guest.log", dir);
        NetLogKeep(dir, L"swh2_net_guest.log");
        FILE *gf = _wfopen(guestLog, L"w");
        if (gf)
        {
            fprintf(gf, "SWH2 co-op: the guest's log as it came to the host (host game started %04d-%02d-%02d %02d:%02d:%02d)\n",
                    t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            fclose(gf);
        }
        NetTcpSetGuestLog(guestLog);
    }
    _snwprintf(crewPath, MAX_PATH, L"%s\\swh2_net_crew.txt", dir);
    DeleteFileW(crewPath);
    _snwprintf(statusPath, MAX_PATH, L"%s\\swh2_net_status.txt", dir);
    DeleteFileW(statusPath);
    _snwprintf(focusPath, MAX_PATH, L"%s\\swh2_net_focus.txt", dir);
    DeleteFileW(focusPath);
    _snwprintf(wonPath, MAX_PATH, L"%s\\swh2_net_won.txt", dir);
    DeleteFileW(wonPath);
    _snwprintf(movePath, MAX_PATH, L"%s\\swh2_net_move.txt", dir);
    _snwprintf(motionPath, MAX_PATH, L"%s\\swh2_net_motion.log", dir);
    DeleteFileW(movePath);
    GhostPaths(dir);
    _snwprintf(combatPath, MAX_PATH, L"%s\\swh2_net_combat.txt", dir);
    DeleteFileW(combatPath);
    _snwprintf(swapPath, MAX_PATH, L"%s\\swh2_net_swap.txt", dir);
    if (me == 2) DeleteFileW(swapPath);   /* the host's keeps its player's last answer (a resumed mission) */
    {
        /* tests: the mission Lua hands the crew to the game's AI (coop.lua C.netAiCrew) */
        wchar_t ai[MAX_PATH];
        _snwprintf(ai, MAX_PATH, L"%s\\swh2_net_aicrew.txt", dir);
        if (aiCrew) { FILE *af = _wfopen(ai, L"w"); if (af) { fputs("faction\n", af); fclose(af); } }
        else DeleteFileW(ai);
    }

    CampaignStart();
    if (hostPort > 0)
        NetLog(NetTcpHost(bindAddr, hostPort, outPath) ? "# host: guests connect to %s port %d" : "# ERROR: host on %s port %d not started",
               bindAddr[0] ? bindAddr : "any address,", hostPort);
    if (steamMode == 1 && hostPort > 0)
        NetLog(SteamNetHost(hostPort, myName, sessionInfo, 1) ? "# host: Steam lobby for friends (Join game in the Steam friends list, swh2_steam.log)"
                                                              : "# ERROR: host: no Steam here (GOG copy?): guests join by address only");
    if (steamMode == 2 && live)
        NetLog(SteamNetJoin(steamId, guestPort) ? "# guest: through Steam (%llu, swh2_steam.log), slot %d" : "# ERROR: guest: no Steam here (%llu): no connection, slot %d",
               steamId, GuestSlotIndex() + 1);
    if (live && !NetTcpGuest(arg, guestPort, replayPath)) NetLog("# ERROR: no network thread for the guest");

    if (me)
    {
        static const unsigned char canSelect[] = { 0x48,0x89,0x5c,0x24,0x18,0x56,0x48,0x83,0xec,0x20,0x48,0x8b,0xf1,0x8b,0xda };
        realCanSelect = (CanSelect_t)InlineHook(RVA_CanSelect, canSelect, sizeof canSelect, (void *)HookCanSelect);
        NetLog(realCanSelect ? "# %s: only the own crew can be selected" : "# ERROR: %s: selection hook not installed", me == 1 ? "host" : "guest");
        static const unsigned char cameraPan[] = { 0x48,0x89,0x4c,0x24,0x08,0x48,0x83,0xec,0x48,0x48,0xc7,0x04,0x24,0xfe,0xff,0xff,0xff };
        realCameraPan = (CameraPan_t)InlineHook(RVA_CameraPan, cameraPan, sizeof cameraPan, (void *)HookCameraPan);
        static const unsigned char cameraTarget[] = { 0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x6c,0x24,0x18,0x48,0x89,0x74,0x24,0x20 };
        realCameraTarget = (CameraTarget_t)InlineHook(RVA_CameraTarget, cameraTarget, sizeof cameraTarget, (void *)HookCameraTarget);
        if (!realCameraTarget) NetLog("# ERROR: camera target hook not installed: the camera follows the other player's crewmates");
        if (!realCameraPan) NetLog("# ERROR: camera pan hook not installed: the co-op camera pans show the letterbox");
        static const unsigned char skipMode[] = { 0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x20 };
        realSkipMode = (SkipMode_t)InlineHook(RVA_SkipMode, skipMode, sizeof skipMode, (void *)HookSkipMode);
        NetLog(realSkipMode ? "# skipping actions off (the skip button would end them in one game only)" : "# ERROR: skip button hook not installed");
        static const unsigned char skipUpdate[] = { 0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x60,0x80,0x79,0x46,0x00 };
        realSkipUpdate = (SkipUpdate_t)InlineHook(RVA_SkipUpdate, skipUpdate, sizeof skipUpdate, (void *)HookSkipUpdate);
        static const unsigned char convContinue[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20 };
        realConvContinue = (ConvContinue_t)InlineHook(RVA_ConvContinue, convContinue, sizeof convContinue, (void *)HookConvContinue);
        if (!realConvContinue) NetLog("# ERROR: dialogue press hook not installed: dialogue lines not shared");
        NetLog(realSkipUpdate ? "# cutscene skips go to both games" : "# ERROR: cutscene skip hook not installed: a skip skips in one game only");
        static const unsigned char slotUpdate[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x7c,0x24,0x10,0x55,0x48,0x8b,0xec,0x48,0x83,0xec,0x50 };
        DWORD findChild = ExeRva(RVA_FindChild);
        if (findChild) atFindChild = base + findChild;
        realSlotUpdate = findChild ? (SlotUpdate_t)InlineHook(RVA_SlotUpdate, slotUpdate, sizeof slotUpdate, (void *)HookSlotUpdate) : NULL;
        if (!realSlotUpdate) NetLog("# ERROR: party slot hook not installed: no owner colours on the portraits");
        static const unsigned char gameUpdate[] = { 0x48,0x8b,0xc4,0x56,0x57,0x41,0x56,0x48,0x81,0xec,0x30,0x05,0x00,0x00 };
        static const unsigned char checkpoint[] = { 0x40,0x57,0x48,0x83,0xec,0x30,0x48,0xc7,0x44,0x24,0x20,0xfe,0xff,0xff,0xff };   /* push rdi has a REX byte */
        realGameUpdate = (GameUpdate_t)InlineHook(RVA_GameUpdate, gameUpdate, sizeof gameUpdate, (void *)HookGameUpdate);
        realCheckpoint = (Checkpoint_t)InlineHook(RVA_Checkpoint, checkpoint, sizeof checkpoint, (void *)HookCheckpoint);
        NetLog(realGameUpdate && realCheckpoint ? "# %s: checkpoint loads followed" : "# ERROR: %s: checkpoint hooks not installed", me == 1 ? "host" : "guest");
        static const unsigned char ptsWait[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20 };
        realPtsWait = (PtsWait_t)InlineHook(RVA_PtsWait, ptsWait, sizeof ptsWait, (void *)HookPtsWait);
        static const unsigned char ptsPick[] = { 0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0x6c,0x24,0xd9 };
        realPtsPick = (PtsPickAction_t)InlineHook(RVA_PtsPickAction, ptsPick, sizeof ptsPick, (void *)HookPtsPick);
        if (!realPtsPick && me == 2) NetLog("# ERROR: aim mode hook not installed: the weapon goes down until the shot comes back");
        static const unsigned char turnOverPts[] = { 0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x57,0x48,0x8d,0x68,0x88,0x48,0x81,0xec,0x60,0x01,0x00,0x00 };
        realPlayerTurnOver = (PlayerTurnOver_t)InlineHook(RVA_PlayerTurnOver, turnOverPts, sizeof turnOverPts, (void *)HookPlayerTurnOver);
        NetLog(realPlayerTurnOver ? "# evacuation: only the host gets the Evacuate Now? window" : "# ERROR: evacuation hook not installed: both games ask Evacuate Now?");
        if (!realPtsWait) NetLog("# ERROR: %s: wait hook not installed: a guest's wait is not sent to the host", me == 1 ? "host" : "guest");
        static const unsigned char aimUpdate[] = { 0x48,0x8b,0xc4,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57 };
        AimResolve();
        realAimUpdate = atTraceMake ? (AimUpdate_t)InlineHook(RVA_AimUpdate, aimUpdate, sizeof aimUpdate, (void *)HookAimUpdate) : NULL;
        static const unsigned char cursorNode[] = { 0x48,0x8b,0xc4,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xa8,0x38,0xff,0xff,0xff };
        realCursorNode = (CursorNode_t)InlineHook(RVA_CursorNode, cursorNode, sizeof cursorNode, (void *)HookCursorNode);
        if (!realCursorNode) NetLog("# ERROR: %s: tile cursor hook not installed: the players don't see where the other one moves", me == 1 ? "host" : "guest");
        if (!realAimUpdate) { atTraceMake = NULL; NetLog("# ERROR: %s: aim hook not installed: the players don't see each other aim", me == 1 ? "host" : "guest"); }
        static const unsigned char quit[] = { 0x4c,0x8b,0xdc,0x53,0x48,0x83,0xec,0x50,0x49,0xc7,0x43,0xd8,0xfe,0xff,0xff,0xff };
        realQuit = (Quit_t)InlineHook(RVA_Quit, quit, sizeof quit, (void *)HookQuit);
        if (me == 1 && !realQuit) NetLog("# ERROR: host: quit hook not installed: the guest isn't told when the host leaves its battle");
        static const unsigned char menuUpdate[] = { 0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0x6c,0x24,0xc0 };
        realMenuUpdate = (MenuUpdate_t)InlineHook(RVA_MenuUpdate, menuUpdate, sizeof menuUpdate, (void *)HookMenuUpdate);
        if (loaderSlot) SkipLogoMovie();
        if (me == 2)
        {
            NetLog(realGameUpdate && realQuit && realMenuUpdate ? "# guest: the next battle joins without a restart (to the main menu, Continue: by itself)"
                                                                : "# ERROR: guest: main menu hooks not installed: restart the game for the next battle");
            static const unsigned char pauseSystem[] = { 0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x30,0x48,0x8d,0x99,0x90,0x00,0x00,0x00 };
            realPauseSystem = (PauseSystem_t)InlineHook(RVA_PauseSystem, pauseSystem, sizeof pauseSystem, (void *)HookPauseSystem);
            NetLog(realPauseSystem ? "# guest: Load Checkpoint and Abort Mission hidden in the pause menu (the host's battle goes on)"
                                   : "# ERROR: guest: pause menu hook not installed: Load Checkpoint / Abort Mission leave the host's battle");
        }
    }
    realRequestAction = (RequestAction_t)InlineHook(RVA_RequestAction, requestAction, sizeof requestAction, (void *)HookRequestAction);
    realFactionDone = (FactionDone_t)InlineHook(RVA_FactionDone, factionDone, sizeof factionDone, (void *)HookFactionDone);
    realAiStep = (AiStep_t)InlineHook(RVA_AiStep, aiStep, sizeof aiStep, (void *)HookAiStep);
    static const unsigned char enemyTurn[] = { 0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xa8,0x28,0xfd,0xff,0xff };
    realEnemyTurn = (EnemyTurn_t)InlineHook(RVA_EnemyTurn, enemyTurn, sizeof enemyTurn, (void *)HookEnemyTurn);
    static const unsigned char endActor[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20 };
    realEndActor = (EndActor_t)InlineHook(RVA_EndActor, endActor, sizeof endActor, (void *)HookEndActor);
    if (aiCrew)
    {
        static const unsigned char turnOver[] = { 0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57 };
        realTurnOver = (TurnOver_t)InlineHook(RVA_TurnOver, turnOver, sizeof turnOver, (void *)HookTurnOver);
        static const unsigned char beginFaction[] = { 0x48,0x8b,0xc4,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xa8,0x08,0xff,0xff,0xff };
        realBeginFaction = (BeginFaction_t)InlineHook(RVA_BeginFaction, beginFaction, sizeof beginFaction, (void *)HookBeginFaction);
        NetLog(realTurnOver ? "# ai crew: turn-over hook on" : "# ERROR: ai crew: turn-over hook not set");
    }
    static const unsigned char sceneCreate[] = { 0x48,0x89,0x4c,0x24,0x08,0x55,0x53,0x56,0x57,0x41,0x56,0x41,0x57,0x48,0x8b,0xec };
    realSceneCreate = (SceneCreate_t)InlineHook(RVA_SceneCreate, sceneCreate, sizeof sceneCreate, (void *)HookSceneCreate);
    if (!realSceneCreate) NetLog("# ERROR: mission scene hook not installed: reinforcement decks will differ");
    static const unsigned char spawnReinf[] = { 0x48,0x8b,0xc4,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57 };
    static const unsigned char spawnEntrance[] = { 0x48,0x8b,0xc4,0x4c,0x89,0x40,0x18,0x48,0x89,0x48,0x08,0x55,0x56,0x57 };
    realSpawnReinf = (Spawn_t)InlineHook(RVA_SpawnReinf, spawnReinf, sizeof spawnReinf, (void *)HookSpawnReinf);
    realSpawnEntrance = (Spawn_t)InlineHook(RVA_SpawnEntrance, spawnEntrance, sizeof spawnEntrance, (void *)HookSpawnEntrance);
    if (!realSpawnReinf || !realSpawnEntrance) NetLog("# ERROR: spawn hooks not installed: reinforcements may differ");
    static const unsigned char worldUpdate[] = { 0x48,0x8b,0xc4,0x55,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x8d,0x68,0xa1 };
    realWorldUpdate = (WorldUpdate_t)InlineHook(RVA_WorldUpdate, worldUpdate, sizeof worldUpdate, (void *)HookWorldUpdate);
    static const unsigned char actorPose[] = { 0x48,0x8b,0xc4,0x48,0x89,0x70,0x20,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0x68,0xa1 };
    static const unsigned char skinned[] = { 0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x8d,0xa8,0xc8,0xfd,0xff,0xff };
    DWORD poseRet = ExeRva(RVA_ActorPoseFrameRet), skinRet = ExeRva(RVA_SkinnedFrameRet);
    if (realWorldUpdate && poseRet && skinRet)
    {
        atActorPoseFrameRet = base + poseRet;
        atSkinnedFrameRet = base + skinRet;
        realActorPose = (PoseSim_t)InlineHook(RVA_ActorPose, actorPose, sizeof actorPose, (void *)HookActorPose);
        realSkinned = (PoseSim_t)InlineHook(RVA_Skinned, skinned, sizeof skinned, (void *)HookSkinned);
    }
    poseSteps = realActorPose && realSkinned;   /* one without the other: both stay per frame */
    if (me && realWorldUpdate)
    {
        static const unsigned char camUpdate[] = { 0x48,0x8b,0xc4,0x55,0x53,0x56,0x48,0x8b,0xec,0x48,0x83,0xec,0x60,0x48,0x89,0x78,0x10 };
        realCamUpdate = (CamUpdate_t)InlineHook(RVA_CamUpdate, camUpdate, sizeof camUpdate, (void *)HookCamUpdate);
        camFrameOn = realCamUpdate != NULL;
        NetLog(realCamUpdate ? "# camera: updated once per frame, not with each world step" : "# ERROR: camera update hook not installed: the camera goes with the world steps");
    }
    if (me)
    {
        static const unsigned char animComp[] = { 0x48,0x8b,0xc4,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57 };
        realAnimComp = (AnimComp_t)InlineHook(RVA_AnimComp, animComp, sizeof animComp, (void *)HookAnimComp);
        NetLog(realAnimComp ? "# diagnostics: crewmates' animation states, camera targets and the motion of each frame logged (swh2_net_motion.log)"
                            : "# ERROR: animation state hook not installed (diagnostics only)");
    }
    if (mode != NET_OFF) NetLog(poseSteps ? "# poses (skeletons, hit polygons) go with the world steps" : "# ERROR: pose hooks not installed: poses go by the frame time");
    if (mode != NET_OFF) CosmeticRng();   /* record and replay alike */
    if (!realWorldUpdate) NetLog("# ERROR: world update hook not installed: no fixed time step");
    if (!realRequestAction || !realFactionDone || !realSimUpdate || !realAiStep || !realEnemyTurn || !realEndActor)
    {
        /* Whatever got hooked keeps working (the hooks pass everything through); with mode off nothing is logged. */
        NetLog("# ERROR: unexpected code at a hook address (unsupported game version?): RequestAction %s, FactionDone %s, Update %s, AI %s, enemy turn %s, actor end %s",
               realRequestAction ? "ok" : "NO", realFactionDone ? "ok" : "NO", realSimUpdate ? "ok" : "NO", realAiStep ? "ok" : "NO",
               realEnemyTurn ? "ok" : "NO", realEndActor ? "ok" : "NO");
        mode = NET_OFF;
        return;
    }
    char ansi[MAX_PATH * 2];   /* read by the mission Lua (io.open takes ANSI paths) */
    f = _wfopen(modePath, L"w");
    if (f && WideCharToMultiByte(CP_ACP, 0, outPath, -1, ansi, sizeof ansi, NULL, NULL)) fprintf(f, "%s\n", ansi);
    if (f) fclose(f);
}
