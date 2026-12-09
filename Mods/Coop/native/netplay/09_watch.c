/* Per-frame watches: AP, evacuation, TurnWatch, WatchOther, SelectWatch, AI crew in tests, stuck/diagnostics, recast. Part of netplay.c (included in order). */
/* The dialogue / camera flag of the mission Lua without CutsceneHold's quiet count (that one is the replay's). */
static int CutsceneNow(void)
{
    static int on;
    if (frame % 10 == 0)
    {
        FILE *f = _wfopen(cutscenePath, L"r");
        on = f && fgetc(f) == '1';
        if (f) fclose(f);
    }
    return on;
}

/* Ids of the actors of the faction whose turn it is (the turn state's list, as FinishFaction reads it). */
static int CurrentFactionActors(void *sim, int *ids, int max)
{
    int n = 0;
    __try
    {
        char *turn = (char *)FactionDoneObject(sim), *state = turn ? *(char **)(turn + 0x18) : NULL;
        if (!state) return 0;
        for (int *p = *(int **)(state + 0x28), *end = *(int **)(state + 0x30); p < end && n < max; p++) ids[n++] = *p;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return n;
}

/* Host: a crew turn no one can go on with. The game ends the crew's turn itself when the selected crewmate is out of
 * action points and no other one can be selected (PlayerTurnSimulator) — but a command that came over the network is
 * not the PTS's own, and here the guest's crewmates can't be selected: when the turn's last action was the guest's,
 * or the host's last crewmate finished while the guest's still had points, the turn sometimes never ended, in either
 * game (2026-11-28: "both moved, no one can move any more"). When the guest's game did end it, its "gend" saved the
 * day; when neither did, both waited for ever. Now the host ends it itself once the crew acted this turn, the world is
 * quiet for STUCK_FRAMES and no actor of the faction has action points left (the game ends it in a few frames when it
 * does). */
#define STUCK_FRAMES 30   /* was 120 (2 s): the user pressed Wait / Esc in that pause, it felt like a stuck turn */
/* Diagnostics (2026-11-28, laptop test 7: after a mission script's camera both players had nothing to do and no
 * turn end): once the battle has been quiet for 10 s, what each crewmate has left and what holds the turn. */
static void QuietReport(void *sim)
{
    static int lastCmdFrame = -1, toldAt = -1;
    static int lastCount = -1;
    if ((int)seq != lastCount) { lastCount = (int)seq; lastCmdFrame = frame; return; }
    if (frame - lastCmdFrame < 600 || toldAt == lastCmdFrame) return;
    toldAt = lastCmdFrame;
    char text[512];
    int len = sprintf(text, "# quiet 10 s: held %d busy %d cutscene %d replaying %d acted %d/%d crew", HELD(), Busy(sim), CutsceneNow(), replaying, crewActedFor, endsLogged);
    for (int i = 0; i < crewLen && len < 440; i++)
    {
        void *a = FindActor(sim, crewIds[i]);
        int ap = -99;
        if (a) __try { ap = *(int *)((char *)a + 0x90); } __except (EXCEPTION_EXECUTE_HANDLER) { }
        len += sprintf(text + len, " %d:%d%s", crewIds[i], ap, a && HasRecast(a) ? "+recast" : "");
    }
    NetLog("%s", text);
}

static struct { int ao, v, at; char rc[64]; } apPend[32];
static int apPendLen;

/* Guest: turn ends of the host's log this game has played (as the host counts them: from its game start). */
static int EndsPlayed(void)
{
    int ahead = 0;
    for (int k = scriptPos; k < scriptLen; k++) if (script[k].kind == 'e') ahead++;
    return endsArrived - ahead + earlyEnds;
}

static void ApWatch(void *sim)
{
    static int sent[64], scene = -1;
    static char sentRc[64][64];
    if (scene != scenesMade) { scene = scenesMade; for (int i = 0; i < 64; i++) { sent[i] = -99; sentRc[i][0] = 0; } apPendLen = 0; }
    for (int i = 0; i < crewLen && i < 64; i++)
    {
        if (SlotOwner(i) != me) continue;
        void *a = FindActor(sim, crewIds[i]);
        int ap = -99, ao = OrdinalOf(crewIds[i]);
        if (!a || ao < 0) continue;
        __try { ap = *(int *)((char *)a + 0x90); }
        __except (EXCEPTION_EXECUTE_HANDLER) { continue; }
        char rc[64];
        RecastList(a, rc, sizeof rc);
        if (ap == sent[i] && strcmp(rc, sentRc[i]) == 0) continue;
        sent[i] = ap;
        strcpy(sentRc[i], rc);
        char line[160];
        int len = sprintf(line, "ap ao=%d v=%d n=%d", ao, ap, me == 1 ? endsLogged : EndsPlayed());
        if (rc[0]) sprintf(line + len, " rc=%s", rc);
        if (me == 1) { if (hosting) NetLog("%s", line); }
        else if (live) { char g[168]; sprintf(g, "g%s", line); NetTcpSend(g); }
    }
    /* guest: the host's values, once the entries before them are played here */
    int k = 0;
    for (int j = 0; j < apPendLen; j++)
        if (scriptPos >= apPend[j].at) ApSet(apPend[j].ao, apPend[j].v, apPend[j].rc);
        else apPend[k++] = apPend[j];
    apPendLen = k;
}

/* Evacuation (2026-11-29, laptop test 11: "the guest gets the end-the-mission yes/no window too"). The crew's turn over
 * (PlayerTurnSimulator update 0x456580: [pts+0x34] = 0 and the turn manager's "over" 0x484c60) calls 0x45bee0(pts):
 * crew at an evacuation point (0x3a2ba0(0x4166e0(pts)), 0x3a2c90 counts: some there, all of them) -> the window
 * ui_tactics_evacnow (Yes = evacuate = victory, No = the turn ends), else FactionDone. Only the host decides: the
 * guest's game shows nothing but a note (its Yes would win in one game, its No ended the turn ahead of the host's
 * choice) and goes on with the host's "won" (FollowVictory) or turn end. The host's turn ends made by the network code
 * (the guest's gend, TurnWatch) went past the window: they ask the game's own turn-over instead. */
#define RVA_PlayerTurnOver 0x45bee0
#define RVA_EvacSystem 0x4166e0
#define RVA_EvacZones 0x3a2ba0
#define RVA_EvacCount 0x3a2c90
typedef void (*PlayerTurnOver_t)(void *pts);
typedef void *(*EvacSystem_t)(void *pts);
typedef unsigned char (*EvacZones_t)(void *sys);
typedef void (*EvacCount_t)(void *sys, int *there, int *all);
static PlayerTurnOver_t realPlayerTurnOver;
static int evacAskedFor = -1;   /* host: the turn (endsLogged) the window came up in: its answer ends that turn */

static int EvacReady(void *pts)
{
    DWORD sysRva = ExeRva(RVA_EvacSystem), zonesRva = ExeRva(RVA_EvacZones), countRva = ExeRva(RVA_EvacCount);
    if (!pts || !sysRva || !zonesRva || !countRva) return 0;
    __try
    {
        void *sys = ((EvacSystem_t)(base + sysRva))(pts);
        if (!sys || !((EvacZones_t)(base + zonesRva))(sys)) return 0;
        int there = 0, all = 0;
        ((EvacCount_t)(base + countRva))(sys, &there, &all);
        return there > 0 && all >= there;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

/* Guest: told once per turn. Also from its own turn end (gend), which went past this hook: laptop test 17, "pressed wait
 * for evacuation, nothing happened, no notice" while the host got the window. */
static void GuestEvacNote(void)
{
    static int toldFor = -1;
    if (toldFor == endsArrived) return;
    toldFor = endsArrived;
    NetLog("# evacuation: the host decides (no Evacuate Now? window in this game)");
    Notify("evac_host", 0);
}

/* Gather zones (OnZoneGathered): the game checks them only at the tail of 0x45bee0, right after FactionDone (0x3a3000(0x4166e0(pts))).
 * The guest ends the host's crew turn by FactionDone directly (replay), so without this its mission script never saw the zone
 * gathered (2026-12-01, west_caribbea_04: the host went on to the next room, the guest stayed in the first). */
#define RVA_GatherCheck 0x3a3000
typedef void (*GatherCheck_t)(void *sys);
static void GuestGatherCheck(void)
{
    DWORD sysRva = ExeRva(RVA_EvacSystem), checkRva = ExeRva(RVA_GatherCheck);
    if (!lastPts || !sysRva || !checkRva) return;
    __try
    {
        void *sys = ((EvacSystem_t)(base + sysRva))(lastPts);
        if (sys) ((GatherCheck_t)(base + checkRva))(sys);
        NetLog("# gather zones checked after the crew's turn end (as the game's turn-over does)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: gather zone check failed"); }
}

static void HookPlayerTurnOver(void *pts)
{
    lastPts = pts;
    if (me == 2 && live && EvacReady(pts))
    {
        GuestEvacNote();
        return;   /* asked again every frame until the host's win or turn end is played here */
    }
    if (me == 1 && EvacReady(pts))
    {
        evacAskedFor = endsLogged;
        NetLog("# evacuation: Evacuate Now? window (the host's answer goes for both games)");
    }
    inPlayerTurnOver++;
    realPlayerTurnOver(pts);
    inPlayerTurnOver--;
}

/* Host: a turn end of the network code (gend, TurnWatch) at an evacuation point: the game's window instead.
 * 1 = handled (the window is up or was asked for), 0 = end the turn as usual. */
static int EvacInstead(const char *who)
{
    if (!realPlayerTurnOver || !lastPts || !EvacReady(lastPts)) return 0;
    if (evacAskedFor == endsLogged) return 1;   /* already up: the host's answer ends the turn */
    int ids[256], n = mainSim ? CurrentFactionActors(mainSim, ids, 256) : 0;
    for (int i = 0; i < n; i++)
    {
        void *a = FindActor(mainSim, ids[i]);
        if (a && HasPoints(a)) return 1;   /* the host still plays: the game asks itself when the turn is over */
    }
    NetLog("# evacuation: %s would end the turn: the game's Evacuate Now? window instead", who);
    unsigned char *asked = (unsigned char *)lastPts + 0x34;
    __try { *asked = 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    HookPlayerTurnOver(lastPts);
    return 1;
}

static void TurnWatch(void *sim)
{
    static int quiet, endedFor = -1;
    QuietReport(sim);
    if (!hosting || HELD() || replaying || crewActedFor != endsLogged || endedFor == endsLogged || Busy(sim) || CutsceneNow())
    {
        quiet = 0;
        return;
    }
    int ids[256], n = CurrentFactionActors(sim, ids, 256), crew = 0;
    for (int i = 0; i < n; i++)
    {
        void *a = FindActor(sim, ids[i]);
        if (!a) continue;
        if (HasPoints(a)) { quiet = 0; return; }
        if (OwnerOf(ids[i])) crew++;
    }
    if (!crew || ++quiet < STUCK_FRAMES) return;
    quiet = 0;
    if (EvacInstead("the host's turn watch")) return;   /* the window (once): its answer ends the turn */
    endedFor = endsLogged;
    void *turn = FactionDoneObject(sim);
    if (!turn) return;
    NetLog("# no crewmate has action points left, yet the turn didn't end: the host ends it");
    replaying = 1;
    replayAs = ORIGIN_PLAYER;
    HookFactionDone(turn);
    replaying = 0;
    replayAs = -1;
}

/* The other player gone: the host takes over the guest's crewmates (after 5 s without a connection, it may come back
 * by itself); the guest goes to the main menu after 15 s — and when the host quit its battle (its "hostleft" line) —
 * where it joins the host's next battle by itself (NetIdle). Both are told with the game's popup (Notify). */
static ULONGLONG quitAt;

static void WatchOther(void)
{
    static int wasConnected, toldLost;
    static ULONGLONG lostAt;
    ULONGLONG now = GetTickCount64();
    static int leftFor = -1;
    if (me == 2 && hostLeftAt && leftFor == scenesMade) hostLeftAt = 0;   /* "hostleft" and the scene: told once */
    if (me == 2 && hostLeftAt)
    {
        hostLeftAt = 0;
        leftFor = scenesMade;
        NetLog("# the host left its battle: to the main menu in a few seconds (the host's next battle joins by itself)");
        Notify("host_left", 0);
        quitAt = now + 6000;
    }
    /* Guest: its battle is lost too (the same battle): whatever its player picks on the failure screen, the old
     * battle's saves are over — only one the host writes from now on joins (its restart, its next battle). */
    static int lostFor = -1;
    if (me == 2 && live && lostFor != scenesMade && frame % 60 == 0 && NetLogHasFrom("# mission over: crew lost", sceneLogAt))
    {
        lostFor = scenesMade;
        long long at = NetTcpBase() + scriptOffset;
        if (at > needFrom) needFrom = at;
        NetLog("# the battle is lost: the host's next save joins (its restart or next battle), not an older one (host log byte >= %lld)", needFrom);
    }
    if (quitAt && now >= quitAt)
    {
        quitAt = 0;
        NetQuitToMenu();
    }
    /* Host: connected, but no "ready" from the guest's battle for 30 s (its main menu after an error, a hang): its
     * crewmates are the host's — before, the host stood in front of a crewmate no one could move (laptop test 10). */
    static int overFor = -1;   /* the scene whose battle is over (won): the guest's game is on its victory screen too */
    if (me == 1 && guestIn && !guestAway && combatScene == 1 && lastReadyAt && now - lastReadyAt > 30000 && NetTcpState() == NET_TCP_CONNECTED
        && overFor != scenesMade && NetLogHasFrom("\nwon\r\n", sceneLogAt))   /* the Lua's line: text mode, CRLF */
    {
        /* Won: the reward screen of either game sends no "ready" (its battle world stands) — this said "the guest's game
         * doesn't answer" over the host's rewards (2026-11-29, laptop test 11). */
        overFor = scenesMade;
        NetLog("# the battle is won: the guest's silence on its victory screen is no trouble");
    }
    if (me == 1 && guestIn && !guestAway && combatScene == 1 && lastReadyAt && now - lastReadyAt > 30000 && NetTcpState() == NET_TCP_CONNECTED
        && overFor != scenesMade)
    {
        guestAway = 1;
        saveForGuest = 1;   /* the one it comes back from */
        NetLog("# the guest's game says nothing from the battle for 30 s: its crewmates are the host's until it is back");
        Notify("guest_quiet", 0);
    }
    /* Host: a new battle waits for the guest (HELD) — not for ever while it is connected but doesn't come. */
    /* Only a running battle's wait counts, from its own scene: HELD() is true off battles too (combatScene -1 on the
     * map), so a map trip ran the clock and a battle entered together said "not in after 2 minutes" at once, then
     * "the guest is back" (2026-12-07). */
    static ULONGLONG heldSince;
    static int heldScene;
    if (!HELD() || combatScene != 1 || heldScene != scenesMade || NetTcpState() != NET_TCP_CONNECTED) { heldSince = 0; heldScene = scenesMade; }
    else if (!heldSince) heldSince = now;
    else if (now - heldSince > 120000)
    {
        heldSince = 0;
        guestAway = 1;
        saveForGuest = 1;
        NetLog("# the guest is connected but not in the battle after 2 minutes: the host goes on, the guest's crewmates are the host's until it is in");
        Notify("guest_quiet", 0);
    }
    if (NetTcpState() == NET_TCP_CONNECTED) { wasConnected = 1; lostAt = 0; toldLost = 0; return; }
    if (!wasConnected || toldLost) return;
    if (!lostAt) lostAt = now;
    if (me == 1 && now - lostAt > 5000)
    {
        toldLost = 1;
        if (guestAway) return;
        guestAway = 1;
        NetLog("# the connection to the guest is gone: its crewmates are the host's until it is back");
        Notify("guest_lost", 0);
    }
    if (me == 2 && now - lostAt > 15000)
    {
        toldLost = 1;
        NetLog("# no connection to the host for 15 s: to the main menu in a few seconds (the host's next battle joins by itself)");
        Notify("host_lost", 0);
        quitAt = now + 6000;
    }
}

/* The crew's turn with nothing selected (2026-11-28, laptop test 9: "the turn starts but my crewmate isn't selected, I
 * have to press a key first"). At the turn start the game selects the crewmate selected last time or the first one it
 * may select (0x4807d5 -> SelectActor 0x45a210 / 0x45a770) — at that moment the remembered one could be the other
 * player's, or ours without points yet (they come over the network a moment later): nothing got selected. Now, when it
 * is this player's crew's turn, one of its crewmates has points, nothing is selected and the world has been quiet for
 * a while, the first selectable one is selected (0x45a770(PlayerTurnSimulator), the game's own pick). */
#define RVA_SelectFirst 0x45a770
typedef void (*SelectFirst_t)(void *pts);

static void SelectWatch(void *sim)
{
    static int waited;
    static unsigned lastTry;
    DWORD selected = ExeRva(RVA_PtsSelected), first = ExeRva(RVA_SelectFirst);
    void *pts = lastPts, *sel = NULL;
    if (!pts || !selected || !first || combatScene != 1 || HELD() || Busy(sim) || CutsceneNow() || (live && scriptPos < scriptLen) || (live && pending))
    {
        waited = 0;
        return;
    }
    __try { sel = ((PtsSelected_t)(base + selected))(pts); }
    __except (EXCEPTION_EXECUTE_HANDLER) { waited = 0; return; }
    static ULONGLONG emptySince;   /* diagnostics: this player could act, nothing selected since then */
    /* Host: the guest came back while the host had one of the guest's crewmates selected (it played them meanwhile):
     * both players could move that crewmate at once (2026-11-29, a friend's game). The host's own one is selected
     * instead — or none, when it has none with points left (its commands for the guest's are dropped anyway). */
    if (sel && me == 1 && OwnerOf(ActorId(sel)) == 2 && !Mine(ActorId(sel)))
    {
        if (lastTry && frame - lastTry < 60) return;
        lastTry = frame;
        __try { ((SelectFirst_t)(base + first))(pts); sel = ((PtsSelected_t)(base + selected))(pts); }
        __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: selecting a crewmate failed"); return; }
        NetLog(sel && Mine(ActorId(sel)) ? "# the guest is back: the host's own crewmate selected instead of the guest's"
                                         : "# the guest is back: the guest's crewmate is still selected here (no own one to select), its commands are dropped");
        return;
    }
    if (sel)
    {
        if (emptySince && GetTickCount64() - emptySince > 1500)
            NetLog("# timing: %llu ms with a crewmate of this player ready but nothing selected", GetTickCount64() - emptySince);
        emptySince = 0;
        waited = 0;
        return;
    }
    int ids[256], n = CurrentFactionActors(sim, ids, 256), ready = 0;
    for (int i = 0; i < n && !ready; i++)
    {
        int owner = OwnerOf(ids[i]);
        void *a = owner == me || (me == 1 && owner == 2 && guestAway) ? FindActor(sim, ids[i]) : NULL;
        if (a && HasPoints(a)) ready = 1;
    }
    if (!ready) { waited = 0; emptySince = 0; return; }
    if (!emptySince) emptySince = GetTickCount64();
    if (++waited < 40 || (lastTry && frame - lastTry < 120)) return;
    waited = 0;
    lastTry = frame;
    __try { ((SelectFirst_t)(base + first))(pts); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: selecting a crewmate failed"); return; }
    NetLog("# turn: no crewmate of this player was selected: the first one with points selected");
}

/* The turn order (turn state [+0x08..+0x18]: vector of faction names, MSVC std::string = 32 bytes: inline text or pointer,
 * size +0x10, capacity +0x18; [+0x20] = index of the current one) gets the factions of the living actors at each round's
 * begin (0x483c00, new ones appended). The first round begins before the landing, so the AI crew's faction townsfolk
 * (mission_hook.lua aiCrew) had no turn in round 1 (2026-11-29): it is appended here as soon as it's missing. */
static void AiCrewFactions(void *sim)
{
    static int told;
    __try
    {
        char *turn = (char *)FactionDoneObject(sim), *state = turn ? *(char **)(turn + 0x18) : NULL;
        if (!state) return;
        char **v = (char **)(state + 8);
        static int listedFor = -1;
        if (*(int *)(state + 4) != listedFor)   /* diagnostics: the order once per round */
        {
            char text[300];
            int len = sprintf(text, "# ai crew: round %d, turn order:", listedFor = *(int *)(state + 4));
            for (char *s = v[0]; s < v[1] && len < 260; s += 32)
            {
                unsigned long long size = *(unsigned long long *)(s + 0x10), cap = *(unsigned long long *)(s + 0x18);
                len += sprintf(text + len, " %.*s", (int)(size < 30 ? size : 30), cap >= 16 ? *(char **)s : s);
            }
            NetLog("%s (now %d)", text, *(int *)(state + 0x20));
        }
        for (char *s = v[0]; s < v[1]; s += 32)
        {
            unsigned long long size = *(unsigned long long *)(s + 0x10), cap = *(unsigned long long *)(s + 0x18);
            const char *text = cap >= 16 ? *(char **)s : s;
            if (size == 9 && memcmp(text, "townsfolk", 9) == 0) return;
        }
        if (v[1] >= v[2])   /* full (round 1: room for exactly its two): a bigger buffer from the game's heap, the strings moved */
        {
            DWORD newRva = ExeRva(RVA_OpNew);
            size_t n = (size_t)(v[1] - v[0]);
            char *buf = newRva ? (char *)((OpNew_t)(base + newRva))(n + 8 * 32) : NULL;
            if (!buf) { if (!told) { told = 1; NetLog("# ai crew: no room in the turn order for townsfolk"); } return; }
            memcpy(buf, v[0], n);   /* the old buffer is left (the game's heap) */
            v[0] = buf; v[1] = buf + n; v[2] = buf + n + 8 * 32;
        }
        char *s = v[1];
        memset(s, 0, 32);
        memcpy(s, "townsfolk", 9);
        *(unsigned long long *)(s + 0x10) = 9;
        *(unsigned long long *)(s + 0x18) = 15;
        v[1] = s + 32;
        NetLog("# ai crew: townsfolk added to the turn order (%d factions)", (int)((v[1] - v[0]) / 32));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { if (!told) { told = 1; NetLog("# ai crew: the turn order can't be read"); } }
}

/* Network game, the AI crew's turn: the turn's actor list (turn state [+0x28..+0x30], vector<int>; the enemy turn
 * simulator plays those with points) keeps only this game's crewmates (and the non-crew allies on the host). The host
 * then doesn't wait for the guest's crewmates by itself: AiHostHold. */
static void AiOwnFilter(void *sim)
{
    __try
    {
        char *turn = (char *)FactionDoneObject(sim), *state = turn ? *(char **)(turn + 0x18) : NULL;
        if (!state) return;
        int **v = (int **)(state + 0x28), *w = v[0];
        for (int *p = v[0]; p < v[1]; p++)
        {
            int o = OwnerOf(*p);
            if (o ? Mine(*p) : me == 1) *w++ = *p;   /* Mine: the host's own / a guest gone; the guest's own */
        }
        if (w != v[1]) { NetLog("# ai crew: %d actor(s) of the other game left out of this game's turn list", (int)(v[1] - w)); v[1] = w; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

/* Host, the AI crew's turn: not over while the guest is in and has a crewmate alive (its gend ends it). */
static int AiHostHold(void)
{
    if (me != 1 || !AI_TURN(mainSim) || guestAway || NetTcpState() != NET_TCP_CONNECTED || aiEndedAt == endsLogged) return 0;
    for (int i = 0; i < crewLen; i++)
        if (OwnerOf(crewIds[i]) == 2 && FindActor(mainSim, crewIds[i])) return 1;
    return 0;
}

/* Guest, the AI crew's turn: once its AI is through with its own crewmates (none in the AI list, none with points) and
 * the host has played what was sent, the host is asked to end the allies' turn (it waits for that: commands over the
 * network cost the guest's crewmates no points at the host). */
static void AiGuestDone(void *sim)
{
    static int quiet;
    if (me != 2 || !AI_TURN(sim) || Busy(sim) || pending || scriptPos < scriptLen || CutsceneNow()) { quiet = 0; return; }
    int ids[256], n = CurrentFactionActors(sim, ids, 256);
    for (int i = 0; i < n; i++)
    {
        void *a = OwnerOf(ids[i]) == 2 && Mine(ids[i]) ? FindActor(sim, ids[i]) : NULL;
        if (a && HasPoints(a)) { quiet = 0; return; }
    }
    if (++quiet < 30) return;
    quiet = 0;
    SendEnd("the guest's AI crew has no points left");
}

/* The turn manager's "is this faction's turn over?" (0x483b40 -> 0x484c60, bool): it goes on to the next faction
 * whatever FactionDone does, so turns are held here (tests, aicrew; hooked only then): the host's allies' turn until the
 * guest's gend (AiHostHold), every turn of the guest until the host's turn end is next in its log. */
typedef unsigned char (*TurnOver_t)(void *mgr);
static TurnOver_t realTurnOver;
#define RVA_TurnOver 0x484c60
static unsigned char HookTurnOver(void *mgr)
{
    unsigned char over = realTurnOver(mgr);
    if (!over) return 0;
    if (AiHostHold()) return 0;
    /* Logged on change only (called every frame): row 9 of docs/COOP_STATUS.md, a forced turn-over end then the
     * game's own one. */
    static int lastHeld = -1;
    int held = me == 2 && live && !gaveUp && !(scriptPos < scriptLen && script[scriptPos].kind == 'e')
        && !(hostEndedFa[0] && FactionIs(mainSim, hostEndedFa));   /* any turn: the host's end first */
    if (me == 2 && live && held != lastHeld)
        NetLog("# turn-over gate: %s (script %d/%d head '%c', host ended '%s', faction here '%s', w=%llu)", held ? "held" : "open",
               scriptPos, scriptLen, scriptPos < scriptLen ? script[scriptPos].kind : '-', hostEndedFa, mainSim ? FactionName(mainSim) : "", worldSteps);
    lastHeld = held;
    return held ? 0 : over;
}

/* Begin of a faction's turn (0x4845d0(turn manager, index): sets the index, makes the faction's actor list, skips an
 * empty one). Tests (aicrew, hooked only then): logged with the list it made. */
typedef void (*BeginFaction_t)(void *mgr, int index);
static BeginFaction_t realBeginFaction;
#define RVA_BeginFaction 0x4845d0
static void HookBeginFaction(void *mgr, int index)
{
    realBeginFaction(mgr, index);
    hostEndedFa[0] = 0;
    __try
    {
        char *state = *(char **)((char *)mgr + 0x18);
        int now = *(int *)(state + 0x20), **v = (int **)(state + 0x28);
        NetLog("# ai crew: faction %d begun (asked %d), %d actor(s)", now, index, (int)(v[1] - v[0]));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

/* Diagnostics: every 5 s the actors of the turn state (whose turn it is) with their action points. */
static void AiCrewReport(void *sim)
{
    if (aiCrew && combatScene == 1 && frame % 30 == 0) AiCrewFactions(sim);
    if (!aiCrew || combatScene != 1 || frame % 300 != 150) return;
    int ids[64], n = CurrentFactionActors(sim, ids, 64), len;
    char text[600];
    len = sprintf(text, "# ai crew: turn state %d actor(s):", n);
    for (int i = 0; i < n && len < 560; i++)
    {
        void *a = FindActor(sim, ids[i]);
        int ap = -99;
        if (a) __try { ap = *(int *)((char *)a + 0x90); } __except (EXCEPTION_EXECUTE_HANDLER) { }
        len += sprintf(text + len, " %d:%d", ids[i], ap);
    }
    len += sprintf(text + len, " | crew");
    for (int i = 0; i < crewLen && len < 560; i++)
    {
        void *a = FindActor(sim, crewIds[i]);
        int ap = -99, alert = -1;
        if (a) __try { ap = *(int *)((char *)a + 0x90); alert = *(unsigned char *)((char *)a + 0x320); } __except (EXCEPTION_EXECUTE_HANDLER) { }
        len += sprintf(text + len, " %d:ap%d,al%d", crewIds[i], ap, alert);
    }
    len += sprintf(text + len, " | townsfolk turn %d", FactionIs(sim, "townsfolk"));
    NetLog("%s", text);
}

/* Live guest: the replay has not moved for STUCK_MS while the host's log had more for it (2026-11-28, laptop test 9:
 * "the game hangs; ideally it would fix itself after a timeout") — it rejoins the host's battle from a new save. */
#define STUCK_MS 60000
static void StuckWatch(void)
{
    static int pos = -1;
    static ULONGLONG since;
    ULONGLONG now = GetTickCount64();
    if (scriptPos != pos || scriptPos >= scriptLen || HostMovedOn() || combatScene != 1 || !since)
    {
        pos = scriptPos;
        since = now;
        return;
    }
    if (now - since < STUCK_MS) return;
    since = now;
    char why[96];
    sprintf(why, "replay %d of %d stuck for %d s", scriptPos + 1, scriptLen, STUCK_MS / 1000);
    Rejoin(why);
}

/* The game's pak has another Coop Lua than this dll was built with: logged, and the game's popup (the "version"
 * one: an older pak has no newer popups). Once per game. */
static void LuaStale(const char *luaSrc)
{
    static int told;
    if (told) return;
    told = 1;
    NetLog("# ERROR: the game's NE Co-op scripts are from another version (Lua src %s, dll src:%s): click Apply to game in the loader", luaSrc, SWH2COOP_SRC);
    Notify("version", 0);
}

static void Diagnostics(ULONGLONG now, ULONGLONG gap)
{
    static ULONGLONG since, hitchToldAt;
    if (!me || combatScene != 1) return;
    stats.frames++;
    if (gap < 5000 && gap > stats.gapMax) stats.gapMax = gap;
    /* a gap of seconds = pause menu / alt-tab / loading, not a hitch */
    if (gap > 250 && gap < 5000) { stats.hitches++; if (now - hitchToldAt > 5000) { hitchToldAt = now; NetLog("# timing: frame hitch %llu ms (replay %d/%d, pending %d)", gap, scriptPos, scriptLen, pending); } }
    if (me == 2 && joinStartedAt && scriptLen - scriptPos <= 2 && !Busy(mainSim))
    {
        NetLog("# timing: caught up with the host %llu ms after the join began", now - joinStartedAt);
        joinStartedAt = 0;
    }
    if (me == 2 && pending && pendingSentAt && now - pendingSentAt > 3000)
    {
        NetLog("# timing: %d command(s) sent 3 s ago, still not back from the host", pending);
        pendingSentAt = now;   /* told again in 3 s */
    }
    if (!since) since = now;
    if (now - since < 60000) return;
    double secs = (now - since) / 1000.0;
    NetLog("# stats %.0f s: %.1f fps, longest frame %llu ms, %d hitches; world lag behind the host avg %.1f max %lld steps; command round trip avg %llu max %llu ms (%d); replay waiting %d, pending %d, net %d",
           secs, stats.frames / secs, stats.gapMax, stats.hitches, stats.lagN ? (double)stats.lagSum / stats.lagN : 0.0, stats.lagMax,
           stats.rttN ? stats.rttSum / stats.rttN : 0, stats.rttMax, stats.rttN, scriptLen - scriptPos, pending, NetTcpState());
    memset(&stats, 0, sizeof stats);
    since = now;
}

/* Doors (2026-11-29, laptop test 11: "a door opened — by either player — and my crewmate still can't walk through it
 * until someone moves; and clicking the door seemed to do nothing"). The tiles a selected crewmate can reach are the
 * PlayerTurnSimulator's, made when it selects or acts itself; a door / switch command of the network goes straight to
 * RequestAction, so they stayed as they were. Once such a command is over, the selected crewmate of this player (in
 * move mode, no action picked: [pts + 0x30] < 0) gets the reset the game's own selection does: 0x458e20(pts, -1, 0).
 * Not seen in a game yet: logged once. */
static void PathRefresh(void *sim)
{
    if (!pathDirtyAt || frame - pathDirtyAt < 10 || Busy(sim) || CutsceneNow()) return;
    pathDirtyAt = 0;
    DWORD pick = ExeRva(RVA_PtsPickAction), selected = ExeRva(RVA_PtsSelected);
    if (!lastPts || !pick || !selected) return;
    static int told;
    __try
    {
        void *actor = ((PtsSelected_t)(base + selected))(lastPts);
        if (!actor || !Mine(ActorId(actor)) || *(int *)((char *)lastPts + 0x30) >= 0) return;
        (realPtsPick ? realPtsPick : (PtsPickAction_t)(base + pick))(lastPts, -1, 0);
        if (!told) { told = 1; NetLog("# doors: the selected crewmate's reachable tiles made again after a door / switch of the network (first time)"); }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: doors: the reachable tiles could not be made again"); pathDirtyAt = 0; }
}

/* The Reaper's second shot (2026-11-30, laptop test 12, put off since test 9: "after a kill with the first attack it
 * may walk instead of shooting again or cancelling; once attack is pressed it is right"). The PlayerTurnSimulator's
 * update 0x456580 picks a recast by itself: selected crewmate idle ([actor + 0x1b4] < 0, [+ 0x1d8] = 0), no action
 * picked ([pts + 0x30] < 0) and RecastIndex >= 0 -> usable (0x459ec0) and not to be skipped (0x38ee50 on the actor
 * simulator 0xd50d0([pts + 8])) -> 0x45ad80(pts, index, 0): the recast's aim with its Cancel. With RecastIndex < 0 it
 * shows the move cursor (0x458680). In a network game the kill comes later than the game expects (the guest's
 * gap lines: points 0 first, the recast "rc=4:1" after it) and the move cursor stayed. Now, when this player's own
 * selected crewmate sits idle with a recast and no points for RECAST_FRAMES while another mode is up, the same call
 * is made here (the game's own checks first). */
#define RVA_PtsUsable 0x459ec0
#define RVA_ActorSim 0xd50d0
#define RVA_RecastSkip 0x38ee50
#define RVA_PtsRecast 0x45ad80
#define RECAST_FRAMES 12
typedef unsigned char (*PtsUsable_t)(void *pts, void *actor, int index);
typedef void *(*ActorSim_t)(void *ctx);
typedef unsigned char (*RecastSkip_t)(void *sim, void *actor, int index, unsigned char flag);
typedef void (*PtsRecast_t)(void *pts, int index, unsigned char flag);
static void RecastWatch(void *sim)
{
    static int frames, lastId = -1, fixes, pickedId = -1, pickedTurn = -1;
    static unsigned fixedAt;
    /* Once per crewmate and turn: after the recast shot itself the recast still reads as usable (uses 1) and was picked
     * again — aim mode with only "cancel" (laptop test 17). */
    int turnNow = me == 1 ? endsLogged : endsArrived;
    DWORD selected = ExeRva(RVA_PtsSelected), usable = ExeRva(RVA_PtsUsable), actorSim = ExeRva(RVA_ActorSim),
          skip = ExeRva(RVA_RecastSkip), pick = ExeRva(RVA_PtsRecast), recast = ExeRva(RVA_RecastIndex);
    if (!lastPts || !selected || !usable || !actorSim || !skip || !pick || !recast) return;
    if (Busy(sim) || CutsceneNow() || (me == 2 && pending)) { frames = 0; return; }
    __try
    {
        char *pts = (char *)lastPts, *actor = (char *)((PtsSelected_t)(base + selected))(pts);
        if (!actor || !Mine(ActorId(actor)) || *(char *)(*(char **)(pts + 0x18) + 0x24)) { frames = 0; return; }
        int id = ActorId(actor), r = ((RecastIndex_t)(base + recast))(actor), modeNow = *(int *)(pts + 0x30);
        if (r < 0 || modeNow == r || *(int *)(actor + 0x90) > 0 || *(int *)(actor + 0x1b4) >= 0 || *(void **)(actor + 0x1d8)
            || ActionUses(actor, r) <= 0) { frames = 0; return; }
        if (id == pickedId && turnNow == pickedTurn) { frames = 0; return; }
        if (id != lastId) { lastId = id; frames = 0; }
        if (++frames < RECAST_FRAMES || (fixedAt && frame - fixedAt < 120)) return;
        frames = 0;
        fixedAt = frame;
        int ok = ((PtsUsable_t)(base + usable))(pts, actor, r);
        void *as = ok ? ((ActorSim_t)(base + actorSim))(*(void **)(pts + 8)) : NULL;
        int skipIt = as ? ((RecastSkip_t)(base + skip))(as, actor, r, 1) : -1;
        if (fixes++ < 30)
            NetLog("# recast: crewmate %d idle with recast %d (uses %d) but mode %d (ui %d, flags %d/%d/%d): %s", id, r, ActionUses(actor, r), modeNow,
                   *(unsigned char *)(*(char **)(*(char **)(pts + 0x28) + 0x960) + 0xf0), pts[0x34], pts[0x35], pts[0x36],
                   !ok ? "not usable, left" : skipIt ? "the game would skip it, left" : "picked as the game does");
        if (ok && !skipIt) { pickedId = id; pickedTurn = turnNow; ((PtsRecast_t)(base + pick))(pts, r, 0); }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { static int told; if (!told++) NetLog("# ERROR: recast watch faulted"); frames = 0; }
}

/* Guest, a scene of its own (soloScene): the HUD status and the connection watch only. A mission it started itself
 * (Start Mission on its own world map) is left at once: the missions are the host's (the user, laptop test 11: "the
 * guest must not be able to start missions"); its bar / submarine / shops are its own to walk around in. */
static void SoloTick(void *sim)
{
    static int seen = -1, toldFor = -1;
    static unsigned frames;
    if (seen != scenesMade) { seen = scenesMade; frames = 0; }
    frames++;
    if (me && frame % 30 == 0) WriteStatus(sim);
    if (me) WatchOther();
    if (me == 2 && live) InteriorTick(sim);
    if (me != 2 || !live || toldFor == scenesMade || frames % 15) return;
    if (GetFileAttributesW(combatPath) == INVALID_FILE_ATTRIBUTES) return;   /* the mission Lua's C.Enter: a combat mission */
    toldFor = scenesMade;
    NetLog("# a mission this game started by itself: only the host starts missions — to the main menu (the host's next battle joins by itself)");
    Notify("guest_solo", 0);
    quitAt = GetTickCount64() + 6000;
}
