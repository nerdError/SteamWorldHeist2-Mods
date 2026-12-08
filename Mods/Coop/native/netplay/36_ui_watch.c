/* UI refresh watch (docs/MULTIPLAYER_MAP.md "UI refresh on sync"), netplay on: pass-through hooks (ProbeThunk, any
 * argument count) on the map's crew / loadout / shop UI builders remember the last UI object each ran on and log the
 * call. After a shared op is applied here (gop "op" line on the guest, a guest op on the host) the log shows the UIs
 * seen and, UI_OP_WINDOW_MS later, whether the game redrew any of them by itself. swh2_probe.txt line "uirefresh"
 * (tests only) redraws the last JobUI and inventory panel after each op. Map UIs are members of WorldMapUI (ctor
 * 0x6eb6a0, LoadoutUI at +0x50, PauseUI at +0xa0) shown by a flag and freed with the scene, so the remembered pointers
 * are dropped at every scene start (UiForget). Calls run under SEH. */

#define UI_LOG_HITS 80          /* per hook, then logged only inside an op window */
#define UI_OP_WINDOW_MS 3000

enum { UI_CREWOPEN, UI_CREWREPOP, UI_LOADOUT, UI_INVSET, UI_INVREFRESH, UI_SHOP, UI_CAPHAT, UI_HATREFRESH, UI_EQUIPHATUI, UI_PAUSE, UI_KINDS };

/* Steam RVAs. S = static read, G = guess (to be confirmed by this watch's log lines). */
static const struct { DWORD rva; unsigned char len; const char *hex, *name; } uiHookDefs[UI_KINDS] = {
    /* JobUI (job/cog screen, size 0x228, ctor 0x1a1ca0; child of LoadoutUI [+0x30] and of the crew-select UI 0x163200 [+0x38],
     * freed with the scene) select + populate: (JobUI, ?, &persona view, bool); callers 0x166e1d/0x181dbc/0x1b1980/0x49137d */
    { 0x1a3410, 19, "488bc45541564157488d68a94881eca0000000", "crewopen" },
    /* re-populate the crew screen for its current persona: (ui); S callers job change 0x1a62af, cog toggle 0x1a7f25, hat picks; G persona std::string at ui+0xd0, CrewState at [ui+0x68] */
    { 0x1a62d0, 17, "4055565741554883ec78488db928010000", "crewrepop" },
    /* LoadoutUI open (ui): S sets open flag [ui+0x40]=1 (0x1ac221); only caller the "loadout" scene opener lambda 0x6a53e0 */
    { 0x1abfe0, 20, "4055574156488dac2440ffffff4881ecc0010000", "loadout" },
    /* item inventory panel SetItems (panel, ..) (iteminventoryui, ctor 0x190190): S sets dirty [panel+0x78]=1 (0x191185); 7 callers */
    { 0x1910d0, 14, "488bc4565741564881eca0000000", "invset" },
    /* panel refresh-if-dirty (panel): S `cmp [rcx+0x78],0; je` in the prologue = not hookable; called by the self-test */
    { 0x191990, 0, NULL, "invrefresh" },
    /* shop list build (ui), G args; S ends with 0x191990 */
    { 0x194570, 19, "488bc45541564157488d68a84881ec40010000", "shopbuild" },
    /* EquipCaptainHat; S callers Lua SetHat 0x328825 and 0x1c13e4 (in 0x1c1320, G captain hat UI); not shared by gop */
    { 0xdaff0, 19, "40555657488dac2450ffffff4881ecb0010000", "caphat" },
    /* G refresh after a hat pick in the 0x1b1xxx UI (called at 0x1b16e7 right after EquipHat) */
    { 0x1ae830, 15, "48895c2408488974241048897c2418", "hatrefresh" },
    /* EquipmentUI handler with EquipHat at 0x181c9b (G hat pick in the equipment UI; its caller 0x181ca0 is NOT in gopHatCallers) */
    { 0x181b20, 15, "488bc455488d68a14881ec90000000", "equiphatui" },
    /* PauseUI update (pause), G per frame: S first `cmp byte [rcx+0x88],0` = open flag; logged only when ui/flag change */
    { 0x1bd430, 16, "40534883ec3080b98800000000488bd9", "pause" },
};

static struct { void *ui; ULONGLONG at; DWORD caller; long hits; } uiSeen[UI_KINDS];
static struct { int n; ULONGLONG at; long hits[UI_KINDS]; char op[96]; } uiOp;

static const char *UiCrewPersona(char *ui, char *out)   /* G: std::string at ui+0xd0 */
{
    if (!ui || !MissionStr(ui + 0xd0, out)) strcpy(out, "?");
    return out;
}

static void __cdecl UiHit(int id, ULONG_PTR *frame)
{
    char *ui = (char *)frame[3];
    ULONG_PTR ret = frame[4];
    DWORD caller = ret >= (ULONG_PTR)base && ret < (ULONG_PTR)base + 0x2000000 ? SteamRva((DWORD)(ret - (ULONG_PTR)base)) : 0;
    long n = ++uiSeen[id].hits;
    uiSeen[id].ui = ui;
    uiSeen[id].at = GetTickCount64();
    uiSeen[id].caller = caller;
    int inOp = uiOp.n && uiSeen[id].at - uiOp.at <= UI_OP_WINDOW_MS;
    if (id == UI_PAUSE)
    {
        static void *lastUi;
        static unsigned char lastOpen = 0xff;
        unsigned char open = 0xff;
        MapRead(ui + 0x88, &open, 1);
        if (ui == lastUi && open == lastOpen) return;
        lastUi = ui;
        lastOpen = open;
        NetLog("# ui: pause ui=%p open(+0x88)=%d from=%#x", ui, open, caller);
        return;
    }
    if (n > UI_LOG_HITS && !inOp) return;
    char extra[200] = "", s[MISSION_STR], s2[MISSION_STR];
    unsigned char flag = 0xff;
    void *crewState = NULL;
    switch (id)
    {
    case UI_CREWOPEN:
        _snprintf(extra, sizeof extra, "persona(r8)=%s persona(+0xd0, before)=%s", GopPersona((void *)frame[1], s) ? s : "?", UiCrewPersona(ui, s2));
        break;
    case UI_CREWREPOP:
        MapRead(ui + 0x68, &crewState, 8);
        _snprintf(extra, sizeof extra, "persona(+0xd0)=%s crewstate(+0x68)=%p campaign=%p", UiCrewPersona(ui, s), crewState, gopCampaign);
        break;
    case UI_LOADOUT:
        MapRead(ui + 0x40, &flag, 1);
        _snprintf(extra, sizeof extra, "open(+0x40, before)=%d", flag);
        break;
    case UI_INVSET:
        MapRead(ui + 0x78, &flag, 1);
        _snprintf(extra, sizeof extra, "dirty(+0x78, before)=%d", flag);
        break;
    default:
        _snprintf(extra, sizeof extra, "a2=%llx a3=%llx a4=%llx", (unsigned long long)frame[2], (unsigned long long)frame[1], (unsigned long long)frame[0]);
    }
    char when[48] = "";
    if (inOp) _snprintf(when, sizeof when, " (op %d +%llums)", uiOp.n, uiSeen[id].at - uiOp.at);
    NetLog("# ui: %s ui=%p from=%#x n=%ld %s%s%s", uiHookDefs[id].name, ui, caller, n, extra, when, n == UI_LOG_HITS ? " (last logged outside op windows)" : "");
}

typedef void (*UiFn_t)(void *ui);
static void UiCall(int id, void *ui)
{
    UiFn_t fn = ExeRva(uiHookDefs[id].rva) ? (UiFn_t)((char *)base + ExeRva(uiHookDefs[id].rva)) : NULL;
    if (!fn) { NetLog("# ui self-test: %s not in this build", uiHookDefs[id].name); return; }
    __try { fn(ui); NetLog("# ui self-test: %s(%p) called", uiHookDefs[id].name, ui); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: ui self-test: %s(%p) faulted %#lx", uiHookDefs[id].name, ui, GetExceptionCode()); }
}

/* Scene start: the map UIs are freed with their scene (WorldMapUI dtor 0x6ecfe5): forget them. */
static void UiForget(void)
{
    for (int i = 0; i < UI_KINDS; i++) { uiSeen[i].ui = NULL; uiSeen[i].at = 0; }
    setupWin.ui = NULL;   /* 35_map_setup.c: the LoadoutUI is freed with the scene too */
}

/* The crew screen last seen: JobUI from a select or a re-populate, the newer one. */
static void *UiJob(void) { return uiSeen[UI_CREWOPEN].at > uiSeen[UI_CREWREPOP].at ? uiSeen[UI_CREWOPEN].ui : uiSeen[UI_CREWREPOP].ui; }

static long long UiAge(int id) { return uiSeen[id].at ? (long long)(GetTickCount64() - uiSeen[id].at) : -1; }

/* A shared op just changed campaign data here (n = op number; the host passes its new op number too). */
static void UiAfterOp(int n, const char *op)
{
    char s[MISSION_STR];
    unsigned char loadoutOpen = 0xff, invDirty = 0xff, pauseOpen = 0xff;
    if (uiSeen[UI_LOADOUT].ui) MapRead((char *)uiSeen[UI_LOADOUT].ui + 0x40, &loadoutOpen, 1);
    if (uiSeen[UI_INVSET].ui) MapRead((char *)uiSeen[UI_INVSET].ui + 0x78, &invDirty, 1);
    if (uiSeen[UI_PAUSE].ui) MapRead((char *)uiSeen[UI_PAUSE].ui + 0x88, &pauseOpen, 1);
    NetLog("# ui: op %d (%.60s) applied; last seen: crew(JobUI) %p persona=%s repop %lldms ago (select %lldms ago), loadout %p open=%d, inventory panel %p dirty=%d %lldms ago, shop %p %lldms ago, pause %p open=%d",
           n, op, UiJob(), UiCrewPersona((char *)UiJob(), s), UiAge(UI_CREWREPOP), UiAge(UI_CREWOPEN),
           uiSeen[UI_LOADOUT].ui, loadoutOpen, uiSeen[UI_INVSET].ui, invDirty, UiAge(UI_INVSET), uiSeen[UI_SHOP].ui, UiAge(UI_SHOP), uiSeen[UI_PAUSE].ui, pauseOpen);
    uiOp.n = n;
    uiOp.at = GetTickCount64();
    _snprintf(uiOp.op, sizeof uiOp.op, "%s", op);
    for (int i = 0; i < UI_KINDS; i++) uiOp.hits[i] = uiSeen[i].hits;
    if (!uiRefreshTest) return;
    if (UiJob()) UiCall(UI_CREWREPOP, UiJob());
    if (uiSeen[UI_INVSET].ui && invDirty != 0xff)
    {
        *((unsigned char *)uiSeen[UI_INVSET].ui + 0x78) = 1;
        UiCall(UI_INVREFRESH, uiSeen[UI_INVSET].ui);
    }
}

/* Each frame (NetIdle): closes the op window with what the game redrew in it. */
static void UiTick(void)
{
    if (!uiOp.n || GetTickCount64() - uiOp.at < UI_OP_WINDOW_MS) return;
    char list[160] = "";
    for (int i = 0; i < UI_KINDS; i++)
        if (i != UI_PAUSE && uiSeen[i].hits != uiOp.hits[i])
            _snprintf(list + strlen(list), sizeof list - strlen(list), " %s x%ld", uiHookDefs[i].name, uiSeen[i].hits - uiOp.hits[i]);
    NetLog("# ui: op %d (%.60s): game redrew in %d ms:%s", uiOp.n, uiOp.op, UI_OP_WINDOW_MS, list[0] ? list : " nothing (an open screen keeps the old data)");
    uiOp.n = 0;
}

/* GopInstall time (netplay on). Hooks go in before ProbeHooks, so a probe on the same function is skipped. */
static void UiWatchInstall(void)
{
    unsigned char *code = (unsigned char *)VirtualAlloc(NULL, UI_KINDS * 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    char missing[96] = "";
    for (int id = 0; code && id < UI_KINDS; id++)
    {
        if (!uiHookDefs[id].len) continue;
        unsigned char bytes[32];
        for (unsigned b = 0; b < uiHookDefs[id].len; b++) sscanf(uiHookDefs[id].hex + 2 * b, "%2hhx", &bytes[b]);
        unsigned char *thunk = code + id * 128;
        void *tramp = InlineHook(uiHookDefs[id].rva, bytes, uiHookDefs[id].len, thunk);
        if (!tramp) { _snprintf(missing + strlen(missing), sizeof missing - strlen(missing), " %s", uiHookDefs[id].name); continue; }
        ProbeThunk(thunk, id, tramp, UiHit);
        FlushInstructionCache(GetCurrentProcess(), thunk, 128);
    }
    if (missing[0]) NetLog("# ERROR: ui watch hooks not installed:%s", missing);
}
