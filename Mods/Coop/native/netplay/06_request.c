/* Hooks on RequestAction and FactionDone (record / replay / guest commands), state sync requests, rejoin / resync. Part of netplay.c (included in order). */
static void HookRequestAction(void *sim, void *actor, int index, const void *target, unsigned char flag)
{
    if (soloScene) { realRequestAction(sim, actor, index, target, flag); return; }
    int origin = replaying && depth == 0 ? ORIGIN_REPLAY : Origin(), mainPreview = 0;
    if (origin == ORIGIN_PREVIEW && sim && sim == mainSim)
    {
        /* Previews run on a copy of the world with its own ActorSimulator; this one acts on the real world. */
        origin = OriginOf(1);
        mainPreview = 1;
    }
    if (origin == ORIGIN_PREVIEW) { previews++; realRequestAction(sim, actor, index, target, flag); return; }
    /* Tests (aicrew): the guest's AI command for its own crewmate is its player's command (sent to the host). */
    if (me == 2 && origin == ORIGIN_AI && depth == 0 && AI_TURN(sim) && OwnerOf(ActorId(actor)) == 2 && Mine(ActorId(actor))) origin = ORIGIN_PLAYER;
    if (HELD() && depth == 0 && origin == ORIGIN_PLAYER)
    {
        NetLog("# player command dropped: waiting for the guest to enter the battle");
        return;
    }
    /* Host: a command of its player for the guest's crewmate once the guest is back (selected while it was away): the
     * guest plays it again. The game's automatic ones (fl=1, reload after the last shot) stay. */
    if (me == 1 && depth == 0 && origin == ORIGIN_PLAYER && !flag && OwnerOf(ActorId(actor)) == 2 && !Mine(ActorId(actor)))
    {
        NetLog("# player command for the guest's crewmate %d dropped: the guest is back and plays it", ActorId(actor));
        return;
    }
    if (depth == 0 && (origin == ORIGIN_PLAYER || origin == ORIGIN_AI || origin == ORIGIN_REPLAY)) mainSim = sim;
    if (depth == 0 && sim == mainSim) ScanActors(sim);   /* an actor spawned this frame */

    static unsigned char data[MAX_VEC_BYTES + 8];
    static char hex[2 * (MAX_VEC_BYTES + 8) + 1];
    char name[64], bt[160] = "";
    int type = -1, len = -1;
    __try { len = NetTargetBytes((const unsigned char *)target, data, sizeof data, &type); }
    __except (EXCEPTION_EXECUTE_HANDLER) { len = -1; }
    if (len >= 0) Hex(hex, data, len); else strcpy(hex, "?");
    int id = ActorId(actor), ao = OrdinalOf(id), to = type == 2 && len == 4 ? OrdinalOf(*(int *)data) : -1;
    ActionName(actor, index, name, sizeof name);
    if (depth == 0 && sim == mainSim) { AimDropFor(sim, id); MoveDropFor(id); }

    if (mode == NET_REPLAY && depth == 0 && origin == ORIGIN_PLAYER)
    {
        /* The game acting for the player by itself (automatic reload after the last shot, fl=1): the record has it
         * too; it counts as that entry, which is then not issued again. */
        Entry *head = scriptPos < scriptLen ? &script[scriptPos] : NULL;
        if (head && head->kind == 'c' && head->origin == ORIGIN_PLAYER && len >= 0 && SameCommand(head, id, ao, index, type, data, len, to, flag))
        {
            Sync(head, sim);
            scriptPos++;
            idle = 0;
            NetLog("# the game gave player command %d itself, as in the record", scriptPos);
        }
        else if (live)
        {
            /* The guest's player: the command goes to the host, which decides; it comes back in the host's log. An
             * automatic one (fl=1) the host's game gives too. A second command while one is on its way (a double
             * click) is dropped, unless it belongs to the same frame (move, then the door at its end). */
            if (flag) NetLog("# player command fl=1 (%s) not in the host's log yet: left to the host", name);
            else if (len < 0) NetLog("# DIFF: player command %s with an unreadable target, not sent", name);
            else if (!Mine(id)) NetLog("# player command %s for actor %d dropped: the host's", name, id);
            else if (pending && frame != pendingFrame) NetLog("# player command %s dropped: the previous one is still on its way to the host", name);
            else SendCommand(ao, index, type, data, len, to, flag, name);
            return;
        }
        else NetLog("# DIFF: the game gave a player command the record does not have here");
    }

    if (origin == ORIGIN_LUA && depth == 0 && sim == mainSim) luaSeen++;
    if (origin == ORIGIN_AI && depth == 0 && guest)
        NetLog("# DIFF: the guest's AI gave a command (it should be off): a=%d i=%d n=%s", id, index, name);
    /* Who calls RequestAction from inside an action or from an unknown place. */
    if (depth > 0 || origin == ORIGIN_OTHER || mainPreview) BackTrace(bt, sizeof bt);

    unsigned *r = Rng();
    NetLog("cmd %u o=%s a=%d ao=%d i=%d n=%s t=%d:%s to=%d fl=%u r=%08x:%08x e=%d d=%d f=%u w=%llu pv=%u%s%s", ++seq,
           OriginLabel(origin), id, ao, index, name[0] ? name : "?", type, hex, to, flag, r ? r[0] : 0, r ? r[1] : 0,
           EntityCount(sim), depth, frame, worldSteps, previews, bt, depth == 0 ? bySuffix : ""); RngMark();
    if (hosting && depth == 0 && sim == mainSim && (origin == ORIGIN_PLAYER || (origin == ORIGIN_REPLAY && replayAs < 0) || replayAs == ORIGIN_PLAYER))
    {
        crewActedFor = endsLogged;
        crewCommands++;
        if (!bySuffix[0] && len >= 0) NoteDestination(id, MoveDestination(type, data, len));
    }
    if (me && depth == 0 && sim == mainSim && OwnerOf(id) && !Mine(id)) { otherActing = id; otherActingAt = frame; }
    if (me && depth == 0 && sim == mainSim && (origin == ORIGIN_REPLAY || replaying) && (strstr(name, "door") || strstr(name, "switch")))
        pathDirtyAt = frame;   /* PathRefresh once it is over */
    depth++;
    realRequestAction(sim, actor, index, target, flag);
    depth--;
}

static int EvacReady(void *pts);
static void GuestEvacNote(void);
static void GuestGatherCheck(void);
static int inPlayerTurnOver;

static ULONG_PTR HookFactionDone(void *turn)
{
    if (soloScene) return realFactionDone(turn);
    int origin = replaying ? ORIGIN_REPLAY : Origin();
    if (HELD() && origin == ORIGIN_PLAYER)
    {
        static unsigned told;
        if (frame - told > 60) { told = frame; NetLog("# turn end refused: waiting for the guest to enter the battle"); }
        return 0;
    }
    /* Tests (aicrew): the allies' turn the guest's gend ended is not ended a second time by the turn manager (it goes
     * on to the next faction anyway): that extra turn end held the guest for a turn it had already left. */
    if (aiCrew && hosting && origin != ORIGIN_PREVIEW && origin != ORIGIN_REPLAY && aiEndedAt == endsLogged && AI_TURN(mainSim)) return 0;
    if (origin != ORIGIN_PREVIEW && origin != ORIGIN_REPLAY && AiHostHold())
    {
        static int toldFor = -1;
        if (toldFor != endsLogged) { toldFor = endsLogged; NetLog("# ai crew: the allies' turn waits for the guest's crewmates (its gend)"); }
        return 0;
    }
    if (origin != ORIGIN_PREVIEW && guest && finishedAt && frame - finishedAt <= FINISH_FRAMES)
    {
        char bt[160];
        BackTrace(bt, sizeof bt);
        /* The host's game may also have ended two turns in one frame (a faction with no one left): then it's allowed. */
        Entry *head = scriptPos < scriptLen ? &script[scriptPos] : NULL;
        int hostToo = head && head->kind == 'e' && scriptPos > 0 && script[scriptPos - 1].kind == 'e' && script[scriptPos - 1].frame == head->frame;
        if (endsAfterFinish++ > 0 && !hostToo)
        {
            NetLog("# second turn end right after the enemy turn was finished (o=%s): refused, the host's game had none%s", NetOriginName(origin), bt);
            return 0;
        }
        NetLog("# turn end after the enemy turn was finished (o=%s)%s", NetOriginName(origin), bt);
    }
    if (origin != ORIGIN_PREVIEW)
    {
        if (mode == NET_REPLAY)
        {
            /* A turn end the game gives itself (player after the last action point, scripts, the turn manager) counts
             * as the recorded one at the head. Autoplay has only the player's in its script. */
            Entry *head = scriptPos < scriptLen ? &script[scriptPos] : NULL;
            int ours = guest || origin == ORIGIN_PLAYER || origin == ORIGIN_REPLAY;
            /* The forced turn-over end already stands for this one (guest log 2026-12-09 00:19: both came, the second
             * ended the next turn of the record -> "no turn end in the record" -> rejoin). */
            if (forcedOverFa[0] && origin != ORIGIN_REPLAY)
            {
                int same = guest && origin == ORIGIN_OTHER && mainSim && strcmp(FactionName(mainSim), forcedOverFa) == 0;
                forcedOverFa[0] = 0;
                if (same) { NetLog("# the game's own turn-over end after the forced one: refused"); return 0; }
            }
            /* Automatic player commands (fl=1) the host's game gave and this one didn't (2026-11-28, laptop: the host
             * reloaded twice in one frame after the turn end, the guest's game once) stand before the turn end: they
             * count as done, else this turn end is "not in the record" and the guest falls out of step (it froze). */
            if (ours && head && head->kind == 'c' && head->flag && head->origin == ORIGIN_PLAYER)
            {
                int k = scriptPos;
                while (k < scriptLen && script[k].kind == 'c' && script[k].flag && script[k].origin == ORIGIN_PLAYER) k++;
                if (k < scriptLen && script[k].kind == 'e')
                {
                    NetLog("# %d automatic player command(s) of the record before this turn end skipped (this game didn't give them)", k - scriptPos);
                    scriptPos = k;
                    head = &script[scriptPos];
                }
            }
            if (ours && head && head->kind == 'e')
            {
                if (aiCrew && guest && mainSim) { strncpy(hostEndedFa, FactionName(mainSim), sizeof hostEndedFa - 1); }
                Sync(head, mainSim);
                scriptPos++;
                idle = 0;
                if (origin != ORIGIN_REPLAY) NetLog("# the game ended the turn itself, as in the record (recorded o=%s)", NetOriginName(head->origin));
                if (scriptPos == scriptLen && !live) NetLog("# replay finished: %d entries", scriptLen);
            }
            else if (live && origin == ORIGIN_PLAYER)
            {
                /* The guest's player ended the turn (or the game did after the last action point): the host decides.
                 * If the host's game ends it by itself first, the request is stale there and ignored. */
                SendEnd("the guest's game ended the turn");
                if (EvacReady(lastPts)) GuestEvacNote();   /* the host's window decides: this player is told so */
                return 0;
            }
            else if (live && (origin == ORIGIN_AI || origin == ORIGIN_OTHER) && AI_TURN(mainSim))
            {
                SendEnd("the guest's AI is done with its crewmates");   /* the host ends the allies' turn */
                return 0;
            }
            else if (live && aiCrew && origin != ORIGIN_REPLAY)
            {
                /* Tests (aicrew): the guest's own turn ends (the mission Lua ending the dummy's turn, the turn manager) ran
                 * ahead of the host's (2026-11-29): only the host's turn end, when it is next, ends a turn here. */
                static int toldFor = -1;
                if (toldFor != endsArrived) { toldFor = endsArrived; NetLog("# turn end (o=%s) before the host's: waits for it", NetOriginName(origin)); }
                return 0;
            }
            else if (ours && live && !head)
            {
                /* The guest's game got there first (the host's line is on its way): the next turn end that arrives is
                 * this one. */
                earlyEnds++;
                NetLog("# turn ended (o=%s) before the host's turn end arrived", NetOriginName(origin));
            }
            else if (ours) NetLog("# DIFF: turn ended (o=%s) where the record has no turn end", NetOriginName(origin));
        }
        if (origin != ORIGIN_PLAYER && origin != ORIGIN_REPLAY) endsSeen++;
        void *expected = mainSim ? FactionDoneObject(mainSim) : NULL;
        unsigned *r = Rng();
        endsLogged++;
        char fa[48] = "";
        if (hosting && mainSim && FactionName(mainSim)[0]) sprintf(fa, " fa=%s", FactionName(mainSim));   /* whose turn: the guest ends it only once it is on there */
        NetLog("end %u o=%s r=%08x:%08x e=%d f=%u w=%llu%s%s%s", ++seq, OriginLabel(origin), r ? r[0] : 0, r ? r[1] : 0,
               EntityCount(mainSim), frame, worldSteps, fa, bySuffix, !expected || expected == turn ? "" : "  # object differs from the simulator slot"); RngMark();
    }
    int aiTurnEnd = aiCrew && me && origin != ORIGIN_PREVIEW && AI_TURN(mainSim);
    int crewTurn = 0;
    if (guest && origin != ORIGIN_PREVIEW && !inPlayerTurnOver && mainSim)
    {
        int ids[8], n = CurrentFactionActors(mainSim, ids, 8);
        crewTurn = n > 0 && OrdinalOf(ids[0]) >= 0;
    }
    inFactionDone++;   /* it ends every actor's turn (0x390e20): consequences, not logged as commands */
    ULONG_PTR result = realFactionDone(turn);
    inFactionDone--;
    if (aiTurnEnd) aiEndedAt = endsLogged;
    if (crewTurn) GuestGatherCheck();
    return result;
}

/* The Lua correction answers "<state> <missing>"; *missing = actors alive in the host's state but gone here. */
/* "<state> <missing> <changed>" from the Lua; changed = how many things it corrected (-1 = an older Lua: unknown). */
static int SyncDone(int wanted, int *missing, int *changed)
{
    FILE *f = _wfopen(syncedPath, L"r");
    int n = -1, m = 0, c = -1;
    if (f) { if (fscanf(f, "%d %d %d", &n, &m, &c) < 1) n = -1; fclose(f); }
    if (missing) *missing = n == wanted ? m : 0;
    if (changed) *changed = n == wanted ? c : -1;
    return n == wanted;
}

/* Hard correction (live guest): an actor died here but lives at the host — the soft correction can't bring it back
 * (2026-11-27: the guest's shot killed an enemy the same shot at the host left alive). The guest quits to the menu and
 * joins the host's battle again from the host's latest save, then catches up with its log. At most once a minute. */
static long long needFrom;   /* guest: the host's save must be from this host log byte on (0: any) */
static long long scriptOffset;  /* bytes of the replay file already read */
/* The host is asked for a fresh save ("wantsave": it saves once its battle runs) and this game takes only one written
 * after what it has read: a stuck guest that went back to an old save ended up just as stuck. */
static ULONGLONG rejoinAskedAt;   /* guest: when this game last went to the menu to rejoin (0 = it is back) */
static int hostMenuWait;   /* guest: in the menu because the host quit there off a battle: its input stays free (the host
                            * may never come back; the player must be able to quit) */
static void Rejoin(const char *why)
{
    static ULONGLONG times[3];   /* the last rejoins */
    ULONGLONG now = GetTickCount64();
    if (gaveUp) return;
    /* A rejoin loop (2026-11-29, laptop test 10: rejoin after rejoin, then left in the main menu) stops after the 4th
     * desync within 5 minutes: this game stops following, the host plays the crew. Before, the 2nd within 3 minutes
     * gave up — the user: "it said desync and left me there; it should rejoin by itself" (laptop test 11; that one came
     * from the old slot save loaded by hand: the menu now waits for the dll's Continue, HookMenuUpdate). */
    if (times[2] && now - times[2] < 300000)
    {
        gaveUp = 1;
        NetLog("# ERROR: %s, the 4th time within 5 minutes: this game stops following the host (%s plays the whole crew)", why, hostName[0] ? hostName : "the host");
        NetTcpSend("gaveup");
        Notify("desync_stop", 0);
        return;
    }
    if (!hostSaveSeen && !loaderSave)
    {
        gaveUp = 1;
        NetLog("# ERROR: %s, but the host gives out no save to rejoin from: this game stops following the host (%s plays the whole crew)", why, hostName[0] ? hostName : "the host");
        NetTcpSend("gaveup");
        Notify("desync_stop", 0);
        return;
    }
    times[2] = times[1]; times[1] = times[0]; times[0] = now;
    rejoinAskedAt = now;
    joinStartedAt = now;
    NetLog("# DIFF: %s: rejoining the host from a new save of it", why);
    NetTcpSend("wantsave");
    needFrom = NetTcpBase() + scriptOffset;
    NetQuitToMenu();
}

static void Resync(int missing)
{
    char why[64];
    sprintf(why, "%d actors of the host's state gone here", missing);
    Rejoin(why);
}

static void SyncRequest(int wanted)
{
    FILE *f = _wfopen(syncPath, L"w");
    if (!f) return;
    fprintf(f, "%d", wanted);
    for (int i = 0; i < ordLen; i++) fprintf(f, " %d", ordIds[i]);
    fputc('\n', f);
    fclose(f);
}

/* ---- nicknames (NE Co-op) ----
 * The host logs "name host <nick>" at start (the guest reads it with the host's log); the guest sends "hello <nick>"
 * when it connects (nettcp.c), the host logs "name guest <nick>" (it comes back to the guest the same way).
 * The texts with names (CoopMod.NameKeys: owner labels / modifiers coop_owner_N, the HUD status) are installed with
 * the default names "Host" / "Guest"; each has a template coop_tpl_<key> with {1} = host, {2} = guest. ApplyNames
 * writes the templates with the nicknames into the game's text table whenever they change:
 *   table = *[0xe9fbe8] (the localisation object; HasKey 0x729970 locks +0x90 and searches +0x100), the map at +0x100
 *   is open addressing: capacity +0x18, control bytes +0x20, entries +0x28 (0x40 bytes: key std::string, value
 *   std::string at +0x20); find 0x166110(map, const std::string *key) -> index (= capacity: not there).
 * A longer value gets a buffer from the game's operator new (0xa05748) — its heap, not ours; the old one is left.
 * The nicks (myName, hostName, guestName) are declared with the portrait labels above. */
static int namesDirty = 1;
#define RVA_TextTable 0xe9fbe8
#define RVA_TextFind 0x166110
#define RVA_OpNew 0xa05748
typedef size_t (*TextFind_t)(void *map, const void *key);
typedef void *(*OpNew_t)(size_t);

static const char *const nameKeys[] = {
    "coop_owner_1", "coop_owner_2", "coop_move_1", "coop_move_2",
    "coop_net_host_waiting", "coop_net_host_connected", "coop_net_host_closed", "coop_net_host_failed", "coop_net_host_joining",
    "coop_net_guest_waiting", "coop_net_guest_connected", "coop_net_guest_closed", "coop_net_guest_failed",
    "coop_net_turn_both", "coop_net_turn_p1", "coop_net_turn_p2", "coop_net_turn_enemy",
    "tutorial_coop_net_guest_left", "tutorial_coop_net_guest_left_page1", "tutorial_coop_net_guest_back", "tutorial_coop_net_guest_back_page1",
    "tutorial_coop_net_guest_lost", "tutorial_coop_net_guest_lost_page1", "tutorial_coop_net_host_left", "tutorial_coop_net_host_left_page1",
    "tutorial_coop_net_host_lost", "tutorial_coop_net_host_lost_page1",
    "coop_net_refused_cell", "coop_net_refused_gone", "coop_net_refused_notyours", "coop_net_refused_bad",
    "tutorial_coop_net_version", "tutorial_coop_net_version_page1", "tutorial_coop_net_wait_host", "tutorial_coop_net_wait_host_page1",
    "coop_net_host_loading", "coop_net_host_menu", "coop_net_host_lost", "coop_net_guest_catchup", "coop_net_guest_desync",
    "tutorial_coop_net_guest_desync", "tutorial_coop_net_guest_desync_page1", "tutorial_coop_net_guest_quiet", "tutorial_coop_net_guest_quiet_page1",
    "tutorial_coop_net_desync_stop", "tutorial_coop_net_desync_stop_page1",
    "tutorial_coop_net_evac_host", "tutorial_coop_net_evac_host_page1", "tutorial_coop_net_guest_solo", "tutorial_coop_net_guest_solo_page1",
    "tutorial_coop_net_solo_pick", "tutorial_coop_net_solo_pick_page1", "tutorial_coop_net_solo_guest", "tutorial_coop_net_solo_guest_page1",
    "tutorial_coop_net_solo_host", "tutorial_coop_net_solo_host_page1", "tutorial_coop_net_solo_you", "tutorial_coop_net_solo_you_page1",
};
