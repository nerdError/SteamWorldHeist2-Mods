/* UI refresh watch (docs/MULTIPLAYER_MAP.md "UI refresh on sync"), netplay on: pass-through hooks (ProbeThunk, any
 * argument count) on the map's crew / loadout / shop UI builders remember the last UI object each ran on and log the
 * call. After a shared op is applied here (gop "op" line on the guest, a guest op on the host) the log shows the UIs
 * seen and, UI_OP_WINDOW_MS later, whether the game redrew any of them by itself. swh2_probe.txt line "uirefresh"
 * (tests only) redraws the last crew / loadout UI after each op: whether that UI is still alive is NOT known (no close
 * hook found), so it may crash; calls run under SEH. */

#define UI_LOG_HITS 80          /* per hook, then logged only inside an op window */
#define UI_OP_WINDOW_MS 3000

enum { UI_CREWOPEN, UI_CREWREPOP, UI_LOADOUT, UI_LOADREFRESH, UI_SHOP, UI_CAPHAT, UI_KINDS };

/* Steam RVAs. S = static read, G = guess (to be confirmed by this watch's log lines). */
static const struct { DWORD rva; unsigned char len; const char *hex, *name; } uiHookDefs[UI_KINDS] = {
    /* select a crewmate in the crew (job/cog/hat) screen: (screen, &persona view, ...) -> 0x1a46b0 full populate; S callers 0x1a2c80/0x1a2e10 */
    { 0x1a3410, 19, "488bc45541564157488d68a94881eca0000000", "crewopen" },
    /* re-populate the crew screen for its current persona: (ui); S callers job change 0x1a62af, cog toggle 0x1a7f25, hat picks; G persona std::string at ui+0xd0, CrewState at [ui+0x68] */
    { 0x1a62d0, 17, "4055565741554883ec78488db928010000", "crewrepop" },
    /* loadout UI setup (ui), S sets dirty byte [ui+0x78]=1; called from the "loadout" scene opener lambda 0x6a5440 */
    { 0x1abfe0, 20, "4055574156488dac2440ffffff4881ecc0010000", "loadout" },
    /* loadout refresh-if-dirty (ui): S `cmp [rcx+0x78],0; je` at +6 = not hookable (branch in the prologue); called directly by the self-test */
    { 0x191990, 0, NULL, "loadrefresh" },
    /* shop list build (ui), G args; S ends with 0x191990 */
    { 0x194570, 19, "488bc45541564157488d68a84881ec40010000", "shopbuild" },
    /* EquipCaptainHat; S callers Lua SetHat 0x328825 and 0x1c13e4 (in 0x1c1320, G captain hat UI); not shared by gop */
    { 0xdaff0, 19, "40555657488dac2450ffffff4881ecb0010000", "caphat" },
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
    if (n > UI_LOG_HITS && !inOp) return;
    char extra[160] = "", s[MISSION_STR];
    unsigned char dirty = 0xff;
    void *crewState = NULL;
    switch (id)
    {
    case UI_CREWOPEN:
        _snprintf(extra, sizeof extra, "persona=%s", GopPersona((void *)frame[2], s) ? s : "?");
        break;
    case UI_CREWREPOP:
        MapRead(ui + 0x68, &crewState, 8);
        _snprintf(extra, sizeof extra, "persona(+0xd0)=%s crewstate(+0x68)=%p campaign=%p", UiCrewPersona(ui, s), crewState, gopCampaign);
        break;
    case UI_LOADOUT:
        MapRead(ui + 0x78, &dirty, 1);
        _snprintf(extra, sizeof extra, "dirty(+0x78)=%d", dirty);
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

static long long UiAge(int id) { return uiSeen[id].at ? (long long)(GetTickCount64() - uiSeen[id].at) : -1; }

/* A shared op just changed campaign data here (n = op number; the host passes its new op number too). */
static void UiAfterOp(int n, const char *op)
{
    char s[MISSION_STR];
    unsigned char dirty = 0xff;
    if (uiSeen[UI_LOADOUT].ui) MapRead((char *)uiSeen[UI_LOADOUT].ui + 0x78, &dirty, 1);
    NetLog("# ui: op %d (%.60s) applied; last seen: crew %p persona=%s %lldms ago (opened %lldms ago), loadout %p dirty=%d %lldms ago, shop %p %lldms ago",
           n, op, uiSeen[UI_CREWREPOP].ui, UiCrewPersona((char *)uiSeen[UI_CREWREPOP].ui, s), UiAge(UI_CREWREPOP), UiAge(UI_CREWOPEN),
           uiSeen[UI_LOADOUT].ui, dirty, UiAge(UI_LOADOUT), uiSeen[UI_SHOP].ui, UiAge(UI_SHOP));
    uiOp.n = n;
    uiOp.at = GetTickCount64();
    _snprintf(uiOp.op, sizeof uiOp.op, "%s", op);
    for (int i = 0; i < UI_KINDS; i++) uiOp.hits[i] = uiSeen[i].hits;
    if (!uiRefreshTest) return;
    if (uiSeen[UI_CREWREPOP].ui) UiCall(UI_CREWREPOP, uiSeen[UI_CREWREPOP].ui);
    if (uiSeen[UI_LOADOUT].ui && dirty != 0xff)
    {
        *((unsigned char *)uiSeen[UI_LOADOUT].ui + 0x78) = 1;
        UiCall(UI_LOADREFRESH, uiSeen[UI_LOADOUT].ui);
    }
}

/* Each frame (NetIdle): closes the op window with what the game redrew in it. */
static void UiTick(void)
{
    if (!uiOp.n || GetTickCount64() - uiOp.at < UI_OP_WINDOW_MS) return;
    char list[160] = "";
    for (int i = 0; i < UI_KINDS; i++)
        if (uiSeen[i].hits != uiOp.hits[i])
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
