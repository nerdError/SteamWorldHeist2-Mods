/* Mission setup (loadout) window mirrored to the guest, netplay on (docs/MULTIPLAYER_MAP.md "P3 setup mirror"). Host:
 * StartEncounter 0x69e2d0 on a mission encounter (type 0) opens the loadout ("loadout" scene 0xef460, opener lambda
 * 0x6a53e0 -> LoadoutUI 0x1abfe0) and logs "mapsetup <id> <x> <y> <depth>" (the sub's place, like maploot). Guest: runs
 * StartEncounter on its own encounter there, so the same window opens with its own crew list (read-only: the confirm
 * lambda 0x6a52a0, std::function vtable 0xbbc3c0, is skipped on the guest; the mission starts from the host's
 * "mapmission" line and MissionCrewSet deploys the host's picks). Live picks: LoadoutUI commit 0x1ad6c0(ui) runs after
 * every slot change (assign 0x1ad940, unassign 0x1adae0, open, start); the host logs "mapsetupcrew <id> a,b,-" (crew
 * record names per slot, '-' = empty) and the guest replays them into its open window. Host's cancel (window closed
 * without its confirm) -> "mapsetupend <id>" -> guest runs the Back lambda 0x1b0fc0 on its window.
 * LoadoutUI (V, static): S = [ui] campaign state, crew records [S+0x368..0x370] stride 0x58 with std::string name at +0,
 * slot widgets [ui+0xd8..0xe0] (8-byte pointers, count dynamic), slot record ptr [w+0x7e8] (0 = empty), shown flag
 * [ui+0x40]. Assign 0x1ad940(ui, idx, rec) must not get rec = NULL; empty a slot with 0x1adae0(ui, idx). */
typedef void (*SetupConfirm_t)(void *lambda);
typedef void (*SetupCommit_t)(char *ui);
typedef void (*SetupAssign_t)(char *ui, long long idx, char *rec);
typedef void (*SetupUnassign_t)(char *ui, long long idx);
typedef void (*SetupBack_t)(void *lambda);
typedef void (*InfoLoadout_t)(char *missionInfo, unsigned char toLoadout);
#define RVA_SetupConfirm 0x6a52a0
#define RVA_SetupCommit 0x1ad6c0
#define RVA_SetupAssign 0x1ad940
#define RVA_SetupUnassign 0x1adae0
#define RVA_SetupBack 0x1b0fc0
#define RVA_InfoLoadout 0x6e80c0   /* (mission_info_ui, 1): what the info window's loadout button does; no-op unless [mi+0x20] (info shown) */
#define SETUP_PAGE_WAIT 900        /* map ticks the guest waits for its info window before giving up */
#define SETUP_SLOTS_MAX 8
#define SETUP_CREW_LEN 512
static SetupConfirm_t realSetupConfirm;
static SetupCommit_t realSetupCommit;
static SetupAssign_t setupAssign;
static SetupUnassign_t setupUnassign;
static SetupBack_t setupBack;
static InfoLoadout_t infoLoadout;
static int setupPageWait;   /* guest: > 0 = the host went from the mission info page to the crew page, ticks left to follow */
static struct { int queued, id, depth; float xy[2]; } setupOp;
/* ui = last LoadoutUI the commit ran on (dropped when a new window is opened); host: started = its confirm ran,
 * wasOpen = [ui+0x40] at the last poll, crew = last line sent; guest: crew = host's line not applied yet. */
static struct { char *ui; int id, started, wasOpen, crewQueued; char crew[SETUP_CREW_LEN]; } setupWin;

static int SetupSlots(char *ui, char ***slots)
{
    char **b = NULL, **e = NULL;
    if (!MapRead(ui + 0xd8, &b, 8) || !MapRead(ui + 0xe0, &e, 8) || !b || e < b || e - b > SETUP_SLOTS_MAX) return -1;
    *slots = b;
    return (int)(e - b);
}

/* std::string at s -> out (raw; ',' / blanks / controls -> '?', which then won't match a record). */
static void SetupName(const char *s, char *out, int cap)
{
    size_t len = *(const size_t *)(s + 0x10), room = *(const size_t *)(s + 0x18);
    const char *p = room >= 16 ? *(const char *const *)s : s;
    int k = 0;
    if (len > (size_t)cap - 1) len = (size_t)cap - 1;
    for (size_t i = 0; i < len; i++) out[k++] = p[i] > ' ' && p[i] < 127 && p[i] != ',' ? p[i] : '?';
    out[k] = 0;
}

/* "name0,name1,-": names of the records in the window's slots. */
static int SetupCrewOf(char *ui, char *out, int cap)
{
    char **slots, name[64];
    int n = SetupSlots(ui, &slots), at = 0;
    out[0] = 0;
    if (n < 0) return 0;
    for (int i = 0; i < n; i++)
    {
        char *rec = *(char **)(slots[i] + 0x7e8);
        if (rec) SetupName(rec, name, sizeof name); else strcpy(name, "-");
        at += _snprintf(out + at, cap - at, "%s%s", i ? "," : "", name);
        if (at >= cap - 1) return 0;
    }
    return 1;
}

static void HookSetupCommit(char *ui)
{
    char crew[SETUP_CREW_LEN];
    realSetupCommit(ui);
    if (mode == NET_OFF) return;
    int firstCommit = setupWin.ui != ui;   /* the window just opened: the host pressed the info page's loadout button */
    setupWin.ui = ui;
    if (me != 1) return;
    if (firstCommit) NetLog("mapsetuppage %d", setupWin.id);
    __try
    {
        if (!SetupCrewOf(ui, crew, sizeof crew)) { NetLog("# ERROR: mission setup %d: crew slots unreadable, the guest won't see the picks", setupWin.id); return; }
        if (strcmp(crew, setupWin.crew) == 0) return;
        strcpy(setupWin.crew, crew);
        NetLog("mapsetupcrew %d %s", setupWin.id, crew);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: mission setup %d: reading the crew slots faulted %#lx", setupWin.id, GetExceptionCode()); }
}

static char *SetupRecord(char *S, const char *name)
{
    char *b = NULL, *e = NULL, have[64];
    if (!MapRead(S + 0x368, &b, 8) || !MapRead(S + 0x370, &e, 8) || !b || e < b) return NULL;
    for (char *r = b; r < e; r += 0x58)
    {
        SetupName(r, have, sizeof have);
        if (strcmp(have, name) == 0) return r;
    }
    return NULL;
}

/* Guest: the host's picks into its own open window (empty the differing slots first so no record sits in two). */
static void SetupApplyCrew(char *ui)
{
    char *want[SETUP_SLOTS_MAX] = { 0 }, **slots, *S = NULL, list[SETUP_CREW_LEN], *tok, *ctx = NULL;
    int n = SetupSlots(ui, &slots), k = 0, changed = 0;
    if (n < 0 || !MapRead(ui, &S, 8) || !S) { NetLog("# ERROR: the host's crew picks %d: window slots unreadable here", setupWin.id); return; }
    strcpy(list, setupWin.crew);
    for (tok = strtok_s(list, ",", &ctx); tok && k < n; tok = strtok_s(NULL, ",", &ctx), k++)
    {
        if (strcmp(tok, "-") == 0) continue;
        if (!(want[k] = SetupRecord(S, tok))) NetLog("# ERROR: the host's crew pick %s (slot %d): no such crew member here, slot left empty", tok, k);
    }
    if (k != n) NetLog("# setup: the host's window has %d slots, here %d", k, n);
    for (int i = 0; i < n; i++)
        if (*(char **)(slots[i] + 0x7e8) && *(char **)(slots[i] + 0x7e8) != want[i]) { setupUnassign(ui, i); changed++; }
    for (int i = 0; i < n; i++)
        if (want[i] && *(char **)(slots[i] + 0x7e8) != want[i]) { setupAssign(ui, i, want[i]); changed++; }
    NetLog("# setup: the host's crew picks for mission %d shown here (%s), %d slot changes", setupWin.id, setupWin.crew, changed);
}

/* Guest, FollowRead. */
static void SetupCrewFromLine(const char *p)
{
    int id = 0, at = 0;
    if (sscanf(p, "%d %n", &id, &at) != 1 || !at || strlen(p + at) >= SETUP_CREW_LEN) { NetLog("# ERROR: mapsetupcrew line not understood: %.120s", p); return; }
    setupWin.id = id;
    strcpy(setupWin.crew, p + at);
    setupWin.crewQueued = 1;
}

/* Guest, FollowRead. */
static void SetupPageFromLine(const char *p)
{
    (void)p;
    setupPageWait = SETUP_PAGE_WAIT;
}

/* Guest, map tick: press the info window's loadout button once that window is up here. mission_info_ui =
 * [mapWorldUi+0x80] (WorldMapUI member, docs/MULTIPLAYER_MAP.md). */
static void SetupPageTick(void)
{
    char *info = NULL;
    void *cont = NULL;
    unsigned char shown = 0;
    if (setupPageWait <= 0) return;
    if (!infoLoadout || !mapWorldUi || !MapRead(mapWorldUi + 0x80, &info, 8) || !info) { setupPageWait--; return; }
    /* InfoLoadout is a silent no-op unless shown [mi+0x20] and the continuation std::function [mi+0x60] (both set by
     * MissionInfoShow 0x6e7180) are there. */
    if (!MapRead(info + 0x20, &shown, 1) || !shown || !MapRead(info + 0x60, &cont, 8) || !cont)
    {
        if (--setupPageWait == 0) NetLog("# setup: the host's crew page: not followed, mission info window here: shown %d continuation %p", shown, cont);
        return;
    }
    setupPageWait = 0;
    __try { infoLoadout(info, 1); NetLog("# setup: the host's crew page: loadout button pressed here too"); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: the host's crew page: pressing the loadout button faulted %#lx", GetExceptionCode()); }
}

/* Guest, FollowRead. */
static void SetupEndFromLine(const char *p)
{
    char *ui = setupWin.ui;
    unsigned char open = 0;
    void *lambda[2] = { NULL, NULL };
    setupWin.crewQueued = 0;
    setupPageWait = 0;
    if (!ui || !setupBack || !MapRead(ui + 0x40, &open, 1) || !open) { NetLog("# setup: the host closed mission setup %s; no window open here", p); return; }
    lambda[1] = ui;   /* the Back lambda's capture: ui at +8 */
    __try { setupBack(lambda); NetLog("# setup: the host closed mission setup %s: closed here too", p); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: closing mission setup %s here faulted %#lx", p, GetExceptionCode()); }
}

/* Host, map frame: window closed without the host's confirm = cancelled. */
static void SetupHostTick(void)
{
    unsigned char open = 0;
    if (!setupWin.ui || setupWin.started || !MapRead(setupWin.ui + 0x40, &open, 1)) return;
    if (setupWin.wasOpen && !open)
    {
        NetLog("mapsetupend %d", setupWin.id);
        setupWin.ui = NULL;   /* freed with the scene later: don't poll it */
    }
    setupWin.wasOpen = open;
}

/* HookStartEncounter, host, mission encounter. */
static void SetupNoteEncounter(char *encSim, int id)
{
    float xy[2];
    int depth = 0;
    if (!EncounterPlace(encSim, xy, &depth)) { NetLog("# ERROR: mission setup %d: sub place unreadable, the guest won't see the window", id); return; }
    NetLog("mapsetup %d %.3f %.3f %d", id, xy[0], xy[1], depth);
    setupWin.ui = NULL;
    setupWin.id = id;
    setupWin.started = setupWin.wasOpen = 0;
    setupWin.crew[0] = 0;
}

/* Guest, FollowRead. */
static void SetupFromLine(const char *p)
{
    if (sscanf(p, "%d %f %f %d", &setupOp.id, &setupOp.xy[0], &setupOp.xy[1], &setupOp.depth) != 4) { NetLog("# ERROR: mapsetup line not understood: %.120s", p); return; }
    setupOp.queued = 1;
}

/* Guest, map tick (after LootTick). */
static void SetupTick(char *mapSim)
{
    char *encSim = NULL, *enc;
    int id = 0, type = -1;
    if (setupWin.crewQueued && setupWin.ui && setupAssign && setupUnassign)
    {
        unsigned char open = 0;
        if (MapRead(setupWin.ui + 0x40, &open, 1) && open)
        {
            setupWin.crewQueued = 0;
            __try { SetupApplyCrew(setupWin.ui); }
            __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: showing the host's crew picks %d here faulted %#lx", setupWin.id, GetExceptionCode()); }
        }
    }
    SetupPageTick();
    if (!setupOp.queued) return;
    setupOp.queued = 0;
    if (!realStartEncounter || !encounterAt || !MapRead(mapSim + ENC_SIM, &encSim, 8) || !encSim) { NetLog("# ERROR: the host's mission setup %d: no encounter simulator here, window not shown", setupOp.id); return; }
    enc = encounterAt(encSim, setupOp.xy, setupOp.depth);
    if (!LootRead(enc, &id, &type) || type != ENC_MISSION)
    {
        NetLog("# ERROR: the host's mission setup %d at %.0f,%.0f depth %d: no mission here (type %d), window not shown", setupOp.id, setupOp.xy[0], setupOp.xy[1], setupOp.depth, type);
        return;
    }
    NetLog("# setup: the host opened mission setup %d: showing it here (here %d), read-only", setupOp.id, id);
    setupWin.ui = NULL;   /* the opening window's commit sets it */
    lootApplying = 1;
    realStartEncounter(encSim, enc);
    lootApplying = 0;
    setupPageWait = 0;   /* a new window: the page line of an older one is void */
}

static void HookSetupConfirm(void *lambda)
{
    if (mode != NET_OFF && me != 1) { NetLog("# setup: guest pressed start: ignored, the host starts the mission"); return; }
    setupWin.started = 1;
    realSetupConfirm(lambda);
}

/* LootInstall. */
static void SetupInstall(void)
{
    static const unsigned char confirm[] = { 0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x56, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xe0, 0x00, 0x00, 0x00 };
    static const unsigned char commit[] = { 0x40, 0x57, 0x48, 0x83, 0xec, 0x50, 0x48, 0xc7, 0x44, 0x24, 0x20, 0xfe, 0xff, 0xff, 0xff };
    DWORD assign = ExeRva(RVA_SetupAssign), unassign = ExeRva(RVA_SetupUnassign), back = ExeRva(RVA_SetupBack), info = ExeRva(RVA_InfoLoadout);
    realSetupConfirm = (SetupConfirm_t)InlineHook(RVA_SetupConfirm, confirm, sizeof confirm, (void *)HookSetupConfirm);
    if (!realSetupConfirm) NetLog("# ERROR: mission setup confirm hook not installed: the guest's start button acts by itself");
    realSetupCommit = (SetupCommit_t)InlineHook(RVA_SetupCommit, commit, sizeof commit, (void *)HookSetupCommit);
    if (!realSetupCommit) NetLog("# ERROR: mission setup commit hook not installed: the host's crew picks aren't shown to the guest");
    setupAssign = assign ? (SetupAssign_t)((unsigned char *)base + assign) : NULL;
    setupUnassign = unassign ? (SetupUnassign_t)((unsigned char *)base + unassign) : NULL;
    infoLoadout = info ? (InfoLoadout_t)((unsigned char *)base + info) : NULL;
    setupBack = back ? (SetupBack_t)((unsigned char *)base + back) : NULL;
}
