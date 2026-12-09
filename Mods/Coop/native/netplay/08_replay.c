/* Guest-play test pump, host side of guest commands (HostPlay/HostPump), victory follow, the replay Pump. Part of netplay.c (included in order). */
static void LoadGuestPlay(const wchar_t *path)
{
    static char line[2 * (MAX_VEC_BYTES + 8) + 512];
    static Entry tmp;
    FILE *f = _wfopen(path, L"r");
    if (!f) { NetLog("# ERROR: guest play: no %ls", path); guestPlay = 0; return; }
    int ends = 0, lua = 0;
    while (fgets(line, sizeof line, f))
    {
        int o = NetParseLine(line, &tmp);
        if (o < 0 || o == ORIGIN_PREVIEW || (tmp.kind == 'c' && tmp.depth > 0)) continue;
        if (o == ORIGIN_REPLAY) o = ORIGIN_PLAYER;
        int take = o == ORIGIN_PLAYER && (tmp.kind == 'e' || !tmp.flag);
        tmp.origin = o;
        tmp.endsBefore = ends;
        tmp.luaBefore = lua;
        if (tmp.kind == 'e') ends++;
        if (tmp.kind == 'c' && o == ORIGIN_LUA) lua++;
        if (!take) continue;
        Entry *grown = (Entry *)realloc(play, (playLen + 1) * sizeof(Entry));
        if (!grown) break;
        play = grown;
        play[playLen++] = tmp;
    }
    fclose(f);
    int cmds = 0;
    for (int i = 0; i < playLen; i++) cmds += play[i].kind == 'c';
    NetLog("# guest play: %d player commands and %d player turn ends to send to the host", cmds, playLen - cmds);
}

static void GuestPlayPump(void *sim)
{
    if (!guestPlay || awaitsServed >= awaitsArrived) return;
    if (CutsceneHold() || Busy(sim) || pending) { playIdle = 0; return; }
    if (++playIdle < 10) return;   /* the host's command before the request has been replayed and is over */
    playIdle = 0;
    awaitsServed++;
    /* The host waits for the guest's crewmate at the head of its (same old) record: our next own command is that one. */
    while (playPos < playLen && (play[playPos].kind != 'c' || OwnerOf(IdOfOrdinal(play[playPos].ao, -1)) != 2)) playPos++;
    if (playPos >= playLen || !crewLen)
    {
        NetTcpSend("gskip");
        NetLog("# guest play: asked for a command, none left: skip");
        return;
    }
    Entry *e = &play[playPos++];
    static unsigned char data[MAX_VEC_BYTES + 8];
    memcpy(data, e->data, e->dataLen);
    SendCommand(e->ao, e->index, e->type, data, e->dataLen, e->to, e->flag, e->name);
}

/* ---- host: the guest's commands ---- */
/* A guest command the host doesn't play: the guest hears it in the host's log ("refused ao=<ordinal> <why>", it stops
 * waiting for the command and shows why over its crewmate). The rest of the same guest frame (the door at the end of a
 * refused move) goes the same way. */
static unsigned refusedFrame = ~0u;

static void Refuse(int ao, unsigned guestFrame, const char *why, const char *text)
{
    refusedFrame = guestFrame;
    NetLog("# guest command for actor ordinal %d refused: %s", ao, text);
    NetLog("refused ao=%d %s", ao, why);
}

static void HostPlay(void *sim, const char *line)
{
    if (strcmp(line, "ready") == 0)
    {
        if (!guestIn) NetLog("# the guest is in the battle: it goes on");
        guestIn = 1;
        lastReadyAt = GetTickCount64();
        if (guestAway)
        {
            guestAway = 0;
            NetLog("# the guest is back in the battle: its crewmates are its own again");
            Notify("guest_back", 0);
        }
        return;
    }
    if (strncmp(line, "gap ", 4) == 0)
    {
        int gao, gv;
        char rc[64];
        const char *pn = strstr(line, " n=");
        RcOf(line, rc, sizeof rc);
        if (sscanf(line + 4, "ao=%d v=%d", &gao, &gv) != 2 || OwnerOf(IdOfOrdinal(gao, -1)) != 2) return;
        if (pn && atoi(pn + 3) != endsLogged) { NetLog("# guest's action points for turn %d ignored (this is turn %d)", atoi(pn + 3), endsLogged); return; }
        ApSet(gao, gv, rc);
        return;
    }
    if (strcmp(line, "wantsave") == 0)
    {
        /* The guest rejoins (stuck, or a hard correction): from a save of now, not an old one. */
        NetLog("# the guest rejoins: a save of now asked for; its crewmates are the host's until it is back");
        saveForGuest = 1;
        /* Its game loads the battle again (main menu, Continue): meanwhile no one would play its crewmates. */
        if (!guestAway) Notify("guest_desync", 0);
        guestAway = 1;
        return;
    }
    if (strcmp(line, "gaveup") == 0)
    {
        NetLog("# ERROR: the guest's game is out of step and stopped following: its crewmates are the host's");
        if (!guestAway || strcmp(eventName, "guest_desync") != 0) Notify("guest_desync", 0);
        guestAway = 1;
        return;
    }
    if (strcmp(line, "left") == 0)
    {
        /* The guest's player quit to the main menu (not a rejoin of its own). */
        NetLog("# the guest left the battle: its crewmates are the host's until it is back");
        if (!guestAway) Notify("guest_left", 0);
        guestAway = 1;
        /* Its Continue loads the slot with the host's latest save: without a new one that was the mission start — the
         * guest came back to a door still shut that the host had opened (2026-11-28, laptop test 7). */
        saveForGuest = 1;
        return;
    }
    int ao, index, type = -1, n;
    const char *t = strstr(line, " t="), *pto = strstr(line, " to="), *pfl = strstr(line, " fl=");
    if (sscanf(line, "gcmd ao=%d i=%d", &ao, &index) == 2 && t && pto && pfl)
    {
        static unsigned char data[MAX_VEC_BYTES + 8];
        const char *colon = strchr(t, ':');
        int len = colon && sscanf(t + 3, "%d", &type) == 1 ? FromHex(colon + 1, data, sizeof data) : -1;
        int to = atoi(pto + 4), flag = atoi(pfl + 4), id = IdOfOrdinal(ao, -1);
        const char *pf = strstr(line, " f=");
        unsigned gf = pf ? (unsigned)strtoul(pf + 3, NULL, 10) : ~1u;
        void *actor = id >= 0 ? FindActor(sim, id) : NULL;
        if (!actor) { Refuse(ao, gf, "gone", "no such actor here"); return; }
        if (OwnerOf(id) == 1 && !guestAway) { Refuse(ao, gf, "notyours", "the host's crewmate"); return; }
        if (gf == refusedFrame) { Refuse(ao, gf, "chain", "the command before it in that frame was refused"); return; }
        int node = MoveDestination(type, data, len), taken = node >= 0 ? DestinationTaken(sim, node) : 0;
        if (taken && taken != id) { Refuse(ao, gf, "cell", "the host's crewmate went to that cell meanwhile"); return; }
        const char *pn = strstr(line, " n=");
        if (pn && index != INDEX_WAIT && pn[3] && pn[3] != '?' && pn[3] != '@')
        {
            char here[64];
            ActionName(actor, index, here, sizeof here);
            if (strcmp(here, pn + 3) != 0)
            {
                int at = ActionIndexByName(actor, pn + 3);
                if (at < 0) { Refuse(ao, gf, "noaction", "the crewmate has no such action here"); return; }
                NetLog("# the guest's %s is i=%d here (its i=%d is %s here)", pn + 3, at, index, here);
                index = at;
            }
        }
        otherActive = id;   /* the other player's crewmate: the host's camera follows it when its own crew is done */
        if (index == INDEX_WAIT)
        {
            if (len != 4) { Refuse(ao, gf, "bad", "a wait with a bad target"); return; }
            replaying = 1;
            replayAs = ORIGIN_PLAYER;
            bySuffix = " by=guest";
            RunWait(sim, actor, *(int *)data);
            bySuffix = "";
            replaying = 0;
            replayAs = -1;
            return;
        }
        if (len == 4 && type == 2 && to >= 0) { int tid = IdOfOrdinal(to, *(int *)data); memcpy(data, &tid, 4); }
        unsigned char target[TARGET_SIZE + 8];
        if (len < 0 || !NetBuildTarget(target, type, data, len)) { Refuse(ao, gf, "bad", "a bad target"); return; }
        replaying = 1;
        replayAs = ORIGIN_PLAYER;
        bySuffix = " by=guest";
        HookRequestAction(sim, actor, index, target, (unsigned char)flag);
        bySuffix = "";
        replaying = 0;
        replayAs = -1;
        NetFreeTarget(target);

        /* Autoplay host (test): the old record's command of the guest's actor that it waited for. */
        Entry *head = autoplay && scriptPos < scriptLen ? &script[scriptPos] : NULL;
        if (head && head->kind == 'c' && OwnerOf(IdOfOrdinal(head->ao, head->actor)) == 2)
        {
            scriptPos++;
            guestWait = 0;
            NetLog("# autoplay %d: played by the guest", scriptPos);
        }
        return;
    }
    if (sscanf(line, "gend n=%d", &n) == 1)
    {
        void *turn = FactionDoneObject(sim);
        if (n != endsLogged || !turn) { NetLog("# guest's turn end for turn %d ignored (this is turn %d)", n, endsLogged); return; }
        if (EvacInstead("the guest's turn end")) return;   /* at an evacuation point the host's player decides */
        replaying = 1;
        replayAs = ORIGIN_PLAYER;
        bySuffix = " by=guest";
        HookFactionDone(turn);
        bySuffix = "";
        replaying = 0;
        replayAs = -1;
        return;
    }
    if (strcmp(line, "gskip") == 0)
    {
        Entry *head = autoplay && scriptPos < scriptLen ? &script[scriptPos] : NULL;
        if (head && head->kind == 'c' && OwnerOf(IdOfOrdinal(head->ao, head->actor)) == 2)
        {
            scriptPos++;
            guestWait = 0;
            NetLog("# autoplay %d: the guest has no command for it, skipped", scriptPos);
        }
        return;
    }
    if (strcmp(line, "joined") == 0 || strcmp(line, "rejoin") == 0)
    {
        if (ownerSwap && combatScene == 1) NetLog("swap %d", ownerSwap);   /* a one-crewmate mission the guest plays */
        OwnersLog();
        /* A guest connected (nettcp.c). For one that joins inside the mission (it gets the log from there): the host's
         * name and, in a battle, its actor ordinals (the guest numbers the actors of its loaded save the same way). */
        if (hostName[0]) NetLog("name host %s", hostName);
        if (combatScene == 1) NetLog("convbase %d", ConvDone());
        /* In a battle even when its world stands (a dialogue: the guest that rejoined then got no table, numbered the
         * actors itself, its corrections "killed" enemies and it gave up — 2026-11-29, laptop test 11). */
        if (ordLen > 0 && (GetTickCount64() - worldTick < 2000 || combatScene == 1))
        {
            static char ords[MAX_ACTORS * 8 + 16];
            int k = sprintf(ords, "ords");
            for (int i = 0; i < ordLen && k < (int)sizeof ords - 12; i++) k += sprintf(ords + k, " %d", ordIds[i]);
            NetLog("%s", ords);
        }
        return;
    }
    if (strncmp(line, "hello ", 6) == 0)
    {
        SetName(guestName, line + 6);
        NetLog("name guest %s", guestName);
        WriteCoopSlot();   /* the main menu marks the slot played together with this nick */
        return;
    }
    NetLog("# unknown line from the guest: %.80s", line);
}

/* Plays the guest's lines when the world is free; the commands of one guest frame together. */
static void HostPump(void *sim)
{
    static char line[2 * (MAX_VEC_BYTES + 8) + 128], next[sizeof line];
    static int have;
    if (!have) have = NetTcpPoll(line, sizeof line);
    while (have && (strncmp(line, "gaim ", 5) == 0 || strncmp(line, "gmove ", 6) == 0 || strcmp(line, "gskipcut") == 0))   /* aim, move target, cutscene skip: now, not logged */
    {
        if (line[1] == 's') { skipWantedUntil = GetTickCount64() + SKIP_WINDOW_MS; NetLog("# the guest skipped the cutscene: skipped here too"); }
        else if (line[1] == 'a') AimFromLine(line + 5); else MoveFromLine(line + 6);
        have = NetTcpPoll(line, sizeof line);
    }
    if (!have) return;
    if (Busy(sim) || replaying) return;
    for (;;)
    {
        if (strcmp(line, "ready") != 0 && strcmp(line, "joined") != 0) NetLog("# from the guest: %.120s", line);   /* "ready" comes every few seconds */
        HostPlay(sim, line);
        have = NetTcpPoll(next, sizeof next);
        while (have && (strncmp(next, "gaim ", 5) == 0 || strncmp(next, "gmove ", 6) == 0))
        {
            if (next[1] == 'a') AimFromLine(next + 5); else MoveFromLine(next + 6);
            have = NetTcpPoll(next, sizeof next);
        }
        if (!have) return;
        const char *f1 = strstr(line, " f="), *f2 = strstr(next, " f=");
        int chained = strncmp(line, "gcmd", 4) == 0 && strncmp(next, "gcmd", 4) == 0 && f1 && f2 && atoi(f1 + 3) == atoi(f2 + 3);
        strcpy(line, next);
        if (!chained) return;
    }
}

static int sceneAt[16];   /* guest: the script entry each of the host's scene lines came before */
static long long sceneCheckpoint[16];   /* guest: > 0 = that scene is the host's checkpoint load, host log byte after its line */
static long long sceneByte[16];         /* guest: the host log byte after each scene line */
static long long checkpointLine;        /* guest: a "checkpoint" line arrived (host log byte after it), its scene comes next */
static int saveAfterCheckpoint;         /* host: 1 = a checkpoint was loaded, 2 = its scene made (the old battle's ticks don't count) */
static ULONGLONG checkpointSceneAt;     /* host: when that scene was made */

/* Guest: the host won: tell the mission Lua once everything before the "won" line is played here and the world is
 * quiet — or after 10 s anyway, or at once when the host is in its next scene already (this replay is over). */
static void FollowVictory(void *sim, int movedOn)
{
    if (hostWon < 0 || wonTold) return;
    if (!movedOn && GetTickCount64() - hostWonAt < 10000 && (scriptPos < hostWon || Busy(sim))) return;
    wonTold = 1;
    FILE *f = _wfopen(wonPath, L"w");
    if (f) { fputs("1\n", f); fclose(f); }
    NetLog("# the host won the battle: this game ends it in victory too (replayed %d of %d entries before the host's win)", scriptPos, hostWon);
}

/* Guest: the host is in a scene this game hasn't made (its next mission, the world map). */
static int HostMovedOn(void)
{
    return live && scenePos >= 0 && scenePos < scenesLen && sceneAt[scenePos] <= scriptPos;
}

/* The host's action index, or the index of the same-named action here when this crewmate's list differs. */
static int ReplayActionIndex(void *actor, const Entry *e)
{
    char here[64], list[600];
    if (!e->name[0] || e->name[0] == '?') return e->index;
    ActionName(actor, e->index, here, sizeof here);
    if (strcmp(here, e->name) == 0) return e->index;
    int at = ActionIndexByName(actor, e->name);
    if (at >= 0)
    {
        NetLog("# FIX: replay %d: actor %d action %s is i=%d here (the host's i=%d is %s here)", scriptPos, e->actor, e->name, at, e->index, here[0] ? here : "-");
        return at;
    }
    ActionNames(actor, list, sizeof list);
    NetLog("# DIFF: replay %d: actor %d has no action %s here (the host's i=%d); here: %s", scriptPos, e->actor, e->name, e->index, list);
    return e->index;
}

static void Pump(void *sim)
{
    if (mode != NET_REPLAY || HELD()) return;
    if (live) ReadMore();   /* every frame: each one skipped is lag on the other player's actions (was every 4th) */
    FollowVictory(sim, HostMovedOn());
    while (earlyEnds && scriptPos < scriptLen && script[scriptPos].kind == 'e')
    {
        earlyEnds--;
        scriptPos++;
        NetLog("# turn end %d arrived after the game had ended the turn", scriptPos);
    }
    if (pending && frame - pendingAt > PENDING_TIMEOUT)
    {
        NetLog("# DIFF: %d commands sent to the host did not come back in %d frames", pending, PENDING_TIMEOUT);
        pending = 0;
    }
    /* The host is in a scene this game hasn't made (its next mission, or the world map): what follows belongs there,
     * not to this battle (a guest on its results screen played the host's next mission into its old one). */
    if (HostMovedOn())
    {
        static int toldAt = -1;
        if (toldAt != scriptPos)
        {
            toldAt = scriptPos;
            if (sceneCheckpoint[scenePos] > 0)
            {
                /* The host loaded a checkpoint: its battle starts over from its last save; this guest follows from the
                 * save the host writes once it runs again (not an older one). */
                needFrom = sceneCheckpoint[scenePos];
                rejoinAskedAt = joinStartedAt = GetTickCount64();   /* the menu waits for the dll's Continue */
                NetLog("# the host loaded a checkpoint: to the main menu, joining from its next save (host log byte >= %lld)", needFrom);
                NetQuitToMenu();
            }
            else if (hostWon < 0)
            {
                /* Not won: the host abandoned / retreated from the mission (no "hostleft": that is only the pause
                 * menu's quit). Before, the guest stayed in this battle, frozen (2026-11-28, laptop test 6). */
                NetLog("# the host went on to another scene without winning: this battle is over here too");
                hostLeftAt = GetTickCount64();
                /* Lost, then the host restarted the mission: the guest's main menu took the last save of the LOST
                 * battle (leftMid takes any), replayed it to the host's restart, took that for "the host went on" and
                 * left again — twice, then stood in the menu (2026-11-29, a friend's game). Only a save the host
                 * writes after this scene line (HookSceneCreate asks for one) joins. */
                if (sceneByte[scenePos] > needFrom) needFrom = sceneByte[scenePos];
                rejoinAskedAt = joinStartedAt = GetTickCount64();
                /* A host back on the world map writes no save by itself: without asking, this guest stood in the main
                 * menu for good (2026-12-05 play test). On the map MapSaveRequests takes it; in a restarted battle HostPlay. */
                NetTcpSend("wantsave");
            }
            else NetLog("# the host went on to another scene: this battle's replay stops here");
        }
        return;
    }
    if (scriptPos >= scriptLen) { GuestPlayPump(sim); return; }
    Entry *e = &script[scriptPos];
    if (CutsceneHold()) { idle = 0; return; }
    /* Commands the player gave in the same frame (move, then open the door at its end) go in together: the second
     * one waits in the actor's queue, as in the record. */
    int chained = e->kind == 'c' && scriptPos > 0 && script[scriptPos - 1].kind == 'c' && script[scriptPos - 1].frame == e->frame;
    if (!chained)
    {
        if (Busy(sim)) { idle = 0; return; }
        idle++;
        /* What came before it in the record (enemy turn, turn ends, script commands such as reinforcements) must be
         * over here too — else a command lands in the wrong turn (run 4). After a divergence it may never come. */
        /* Autoplay: the battle may go its own way, only the turn counts. */
        /* Guest: commands and turn ends are all in the script, in order — only script commands (reinforcements) are
         * the game's own and must have come. */
        int behind = autoplay ? endsSeen < e->endsBefore : luaSeen < e->luaBefore;
        if (gatePassed != scriptPos + 1 && behind)
        {
            /* A live guest whose game didn't bring the mission's reinforcements stood frozen 15 s before the rejoin that
             * set it right (2026-11-30, laptop test 12: "the guest just froze, then a desync"): 5 s. */
            if (++gateWait < (live && guest ? LIVE_GATE_TIMEOUT : GATE_TIMEOUT)) return;
            NetLog("# DIFF: replay %d: waited %d frames for turn ends %d/%d, script %d/%d — going on", scriptPos + 1,
                   gateWait, endsSeen, e->endsBefore, luaSeen, e->luaBefore);
        }
        gateWait = 0;
        gatePassed = scriptPos + 1;
        /* A turn end of the host only once that faction's turn (fa= in the host's end line) is on here too — applied
         * between two factions (the turn banner) or still in the one before, it ended the wrong one and the turn order
         * here fell a faction behind (aicrew tests 2026-11-29). In real games too: the host's enemy turn ended in the
         * frame of the guest's gend, the guest forced it during its banner, its next turn never began, no
         * reinforcements, rejoin (laptop tests 12 and 18). */
        if (guest && e->kind == 'e' && (e->name[0] ? !FactionIs(sim, e->name) : !TurnBegun(sim)))
        {
            static int waitFor = -1, waited;
            if (waitFor != scriptPos) { waitFor = scriptPos; waited = 0; }
            /* The host's game had a turn this one skipped (cowbots, then navy on the host; navy at once here): ending
             * it anyway ended the navy turn here, the host's navy end then hit the next turn, spawns diverged (2026-12-06
             * guest logs 17:22, turn end 47). The host's next turn end being for the faction on here = skip this one. */
            if (waited >= 120 && e->name[0] && TurnBegun(sim))
            {
                const char *here = FactionName(sim);
                int k = scriptPos + 1;
                while (k < scriptLen && script[k].kind != 'e') k++;
                if (k < scriptLen && script[k].name[0] && strcmp(script[k].name, here) == 0)
                {
                    NetLog("# DIFF: replay %d: the host's '%s' turn never came here (turn here '%s', the host's next end is for it): skipped",
                           scriptPos + 1, e->name, here);
                    scriptPos++;
                    idle = 0;
                    return;
                }
            }
            if (++waited < 600) { idle = 0; return; }
            if (waited == 600) NetLog("# DIFF: replay %d: the turn the host ended never began here, ended anyway", scriptPos + 1);
        }
        /* The player's turn ends and automatic commands (fl=1: reload after the last shot) and script turn ends are the
         * game's to give; forced late. The host's AI commands and enemy turn ends are only ours (the AI is off). */
        /* A live guest's turn ends are the host's (its own game's are sent there): issued without waiting. */
        int gameGives = e->origin != ORIGIN_AI && (e->kind == 'e' ? !live : e->flag);
        int idleFrames = live && !autoplay ? LIVE_IDLE : IDLE_FRAMES, endWait = live && !autoplay ? LIVE_END_WAIT : END_WAIT;
        /* Ending the enemy turn ourselves keeps the full wait even for a live guest: after LIVE_IDLE frames it came before
         * the enemy turn had begun here (its camera, the mission's turn-begin script): the guest's turn ended first,
         * reinforcements never came, a needless rejoin followed (2026-11-28, nettest --checkpoint, 8/20). */
        /* The turn manager's own end right after a player turn end of the same faction (host: end o=player, then
         * o=other, fa= both the crew's) is the game's to give: it comes once the crew's turn-over is through. Finishing
         * the crew's faction for it instead broke the turn order here: the enemy turn never began, the mission's turn
         * counter didn't tick, its reinforcements never came -> rejoin (2026-12-07 human test, turn ends 19 and 30). */
        int turnOver = guest && e->kind == 'e' && e->origin == ORIGIN_OTHER && e->name[0] && scriptPos > 0 &&
                       script[scriptPos - 1].kind == 'e' && strcmp(script[scriptPos - 1].name, e->name) == 0;
        if (turnOver && idle == TURN_OVER_WAIT)
        {
            strncpy(forcedOverFa, FactionName(sim), sizeof forcedOverFa - 1);
            forcedOverFa[sizeof forcedOverFa - 1] = 0;
        }
        if (turnOver && idle == TURN_OVER_WAIT)
            NetLog("# turn end %d: the game's turn-over didn't come in %d frames: ended here", scriptPos + 1, TURN_OVER_WAIT);
        int enemyEnd = guest && e->kind == 'e' && e->origin == ORIGIN_OTHER && !turnOver;
        if (enemyEnd && idle >= IDLE_FRAMES && clearedFor != scriptPos + 1)
        {
            clearedFor = scriptPos + 1;
            NetLog("# turn end %d: the host's AI was done, turn of %d actors ended (faction here '%s', the host's '%s')", scriptPos + 1, FinishFaction(sim), FactionName(sim), e->name);
        }
        if (idle < (turnOver ? TURN_OVER_WAIT : enemyEnd ? IDLE_FRAMES : gameGives ? endWait : idleFrames)) return;
        if (!autoplay && e->statesBefore > statesSynced)
        {
            if (syncWanted != e->statesBefore)
            {
                syncWanted = e->statesBefore;
                syncWait = 0;
                SyncRequest(syncWanted);
            }
            int missing = 0, changed = -1;
            if (!SyncDone(syncWanted, &missing, &changed) && ++syncWait < SYNC_TIMEOUT) return;
            if (syncWait >= SYNC_TIMEOUT) NetLog("# DIFF: state %d not corrected (no answer from the mission Lua)", syncWanted);
            statesSynced = syncWanted;
            if (missing > 0 && live && guest) { idle = 0; Resync(missing); return; }
            /* The correction may start actions: wait for idle again — unless it changed nothing (the usual case; that
             * second wait was lag on every command of a live guest). */
            if (changed != 0 || Busy(sim)) { idle = 0; return; }
        }
    }
    if (hosting && autoplay && e->kind == 'c' && OwnerOf(IdOfOrdinal(e->ao, e->actor)) == 2 && FindActor(sim, IdOfOrdinal(e->ao, e->actor)))
    {
        /* The guest's actor: the guest plays it (HostPlay counts it as this entry); asked once per entry. */
        if (askedFor != scriptPos + 1) { askedFor = scriptPos + 1; NetLog("await guest %d n=%s ao=%d", scriptPos + 1, e->name, e->ao); }
        if (++guestWait < GUEST_WAIT) return;
        guestWait = 0;
        scriptPos++;
        NetLog("# DIFF: autoplay %d: the guest did not play its command (%s of ordinal %d), skipped", scriptPos, e->name, e->ao);
        return;
    }
    /* Lockstep: the host gave it after w world steps, so it goes in here at that step too (HookWorldUpdate runs the world
     * up to it and holds it there). A world that went past it (held free: actions, a dialogue) counts on from it. */
    if (guest && e->step >= 0 && stepsAligned)
    {
        if ((long long)worldSteps < e->step) return;
        if ((long long)worldSteps > e->step)
        {
            /* Only the count for the lockstep goes back; the world's time (worldClock) goes on: a time going back by
             * seconds is a guess for the guest's crewmate whose animation broke (2026-11-29). */
            NetLog("# world steps: replay %d at step %llu, the host's at %lld: counted from here (%s, %llu steps ahead)", scriptPos + 1, worldSteps, e->step,
                   Busy(sim) ? "an action ran" : "idle", worldSteps - (unsigned long long)e->step);
            worldSteps = (unsigned long long)e->step;
        }
    }
    idle = 0;
    replaying = 1;
    replayAs = e->origin == ORIGIN_PLAYER ? -1 : e->origin;
    if (e->kind == 'e')
    {
        /* The game did not end the turn by itself: as if the player pressed "end turn". */
        void *turn = FactionDoneObject(sim);
        if (turn) HookFactionDone(turn);   /* consumes the entry, logs it as o=replay */
        else { scriptPos++; NetLog("# ERROR: replay %d: no turn object, turn end skipped", scriptPos); }
    }
    else
    {
        scriptPos++;
        void *actor = FindActor(sim, IdOfOrdinal(e->ao, e->actor));
        unsigned char t[TARGET_SIZE + 8];
        static unsigned char data[MAX_VEC_BYTES + 8];
        LocalTargetData(e, data);
        /* The host's AI: the camera goes there (the guest's enemy turn simulator, which moves the camera at the host,
         * doesn't run). The host's player's crewmate: the one the camera follows once this player's crew is done
         * (status line; 2026-11-28 the user found the jumps to every action of the other player jarring). */
        if (actor && live && !e->byGuest && e->depth == 0 && e->origin == ORIGIN_AI) CameraToActor(ActorId(actor));
        if (actor && live && !e->byGuest && e->depth == 0 && e->origin == ORIGIN_PLAYER && !e->flag) otherActive = ActorId(actor);
        /* Its camera target now, before the command, as the game does it (the click, then the action): run after the
         * command (HookSimUpdate, until 2.11.2) it took the camera back from the action's own targets — the grenade
         * the camera follows, the enemy a shot hits (2026-11-29, the user: "the camera jumps where the grenade flew and
         * stops"). */
        if (actor && live && e->byGuest && camDefer.want && camDefer.id == ActorId(actor)) { camDefer.due = 1; CamDeferRun(); }
        if (!actor) NetLog("# DIFF: replay %d: actor %d (ordinal %d) not found, skipped", scriptPos, e->actor, e->ao);
        else if (e->index == INDEX_DONE)
        {
            Sync(e, sim);
            HookEndActor(sim, actor);
        }
        else if (e->index == INDEX_WAIT)
        {
            Sync(e, sim);
            RunWait(sim, actor, e->dataLen == 4 ? *(int *)e->data : -1);
        }

        else if (!NetBuildTarget(t, e->type, data, e->dataLen)) NetLog("# ERROR: replay %d: bad target", scriptPos);
        else
        {
            Sync(e, sim);
            HookRequestAction(sim, actor, ReplayActionIndex(actor, e), t, (unsigned char)e->flag);   /* logs it as o=replay */
            NetFreeTarget(t);
            if (e->byGuest && ownAim.id == ActorId(actor)) OwnAimRelease(sim);   /* the aim mode ends now, as on one PC */
        }
        if (scriptPos == scriptLen && !live) NetLog("# replay finished: %d entries", scriptLen);
    }
    replaying = 0;
    replayAs = -1;
}
