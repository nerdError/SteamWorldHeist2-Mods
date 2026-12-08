/* AI step / enemy turn hooks, spawns, scene creation, record parsing (ReadMore/LoadScript), join reset, logo skip. Part of netplay.c (included in order). */
/* AI order calculation (aisimulator.cpp): RequestOrders 0x449a30 sets state [ai+0x210] = 1 and steps it; the world
 * update steps it every frame (0x4487b0) until it is 0 again. Logged in a record (the steps draw from the shared RNG):
 *   ai <seq> s=<state> a=<actor id> ao=<ordinal> r=<z>:<w> e=<entity counter> f=<frame>
 * The guest's AI is off: its steps are not run (nothing should start one with the enemy turn simulator off). */
static ULONG_PTR HookAiStep(void *ai, void *a2, void *a3, void *a4)
{
    if (soloScene) return realAiStep(ai, a2, a3, a4);
    int state = 0, actor = -1;
    __try { state = *(int *)((char *)ai + 0x210); actor = *(int *)((char *)ai + 0x214); }
    __except (EXCEPTION_EXECUTE_HANDLER) { state = 0; }
    /* Tests (aicrew): each game's AI leaves the other game's crewmates to that game — no orders for them (the AI is
     * done with them at once; that end of theirs is not logged, see HookEndActor). */
    if (me && state >= 1 && state <= 3 && AI_TURN(mainSim) && OwnerOf(actor) && !Mine(actor))
    {
        static int toldFor = -1;
        if (toldFor != endsLogged + endsArrived) { toldFor = endsLogged + endsArrived; NetLog("# ai crew: no orders for the other game's crewmate %d here", actor); }
        __try { *(int *)((char *)ai + 0x210) = 0; } __except (EXCEPTION_EXECUTE_HANDLER) { }
        return 0;
    }
    if (mode != NET_OFF && state >= 1 && state <= 3 && Origin() != ORIGIN_PREVIEW)
    {
        if (guest && !(AI_TURN(mainSim) && OwnerOf(actor) == 2 && Mine(actor)))   /* tests: its own AI crew */
        {
            static int told;
            if (!told++) NetLog("# ai step (state %d, actor %d) not run: the guest's AI is off", state, actor);
            return 0;
        }
        unsigned *r = Rng();
        NetLog("ai %u s=%d a=%d ao=%d r=%08x:%08x e=%d f=%u", ++seq, state, actor, OrdinalOf(actor), r ? r[0] : 0, r ? r[1] : 0, EntityCount(mainSim), frame);
    }
    return realAiStep(ai, a2, a3, a4);
}

static void HookEnemyTurn(void *ets, void *dt)
{
    if (soloScene) { realEnemyTurn(ets, dt); return; }
    if (mainSim && AI_TURN(mainSim))
    {
        /* tests: each game's AI plays its own crewmates; the guest's waits while its last command is on its way / replayed */
        if (guest && (pending || scriptPos < scriptLen || Busy(mainSim))) return;
        AiOwnFilter(mainSim);
    }
    else if (guest) return;
    realEnemyTurn(ets, dt);
}

/* Spawns (run 8): reinforcements spawned by the mission script / the turn manager draw their unit types from the RNG,
 * a frame or two after the turn end the replay synced — cosmetics use the RNG in between, so the replay spawned other
 * units. SpawnReinforcements 0x4099f0 (Lua TriggerReinforcements, the reinforcement decks, SpawnReinforcementsAction)
 * and the entrance spawn 0x40aae0 (Lua SpawnActorsAtEntrance / SpawnCrewmatesAtEntrance) log "spawn r=<z>:<w>"; the
 * replay sets the recorded RNG state before the n-th spawn. Up to 8 arguments are passed on (the hook body does
 * integer work only before the call, so float arguments in xmm registers reach the original untouched). */
typedef ULONG_PTR (*Spawn_t)(void *, void *, void *, void *, void *, void *, void *, void *);
static Spawn_t realSpawnReinf, realSpawnEntrance;
static unsigned spawnZ[256], spawnW[256];
static int spawnsLen, spawnPos;
#define RVA_SpawnReinf 0x4099f0
#define RVA_SpawnEntrance 0x40aae0

/* Live guest: blocks the game (at most ms) until the host's log has more than `have` of something (scene / spawn
 * lines) — the guest runs behind the host, so it normally is there already. */
static void WaitForHost(const int *len, int have, DWORD ms, const char *what)
{
    if (!live || *len > have) return;
    ULONGLONG until = GetTickCount64() + ms;
    while (*len <= have && GetTickCount64() < until && NetTcpState() != NET_TCP_CLOSED) { ReadMore(); if (*len <= have) Sleep(20); }
    if (*len <= have) NetLog("# DIFF: waited %lu ms for the host's %s %d, going on", ms, what, have + 1);
}

static ULONG_PTR SpawnHook(Spawn_t real, void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h)
{
    unsigned *r = Rng();
    int missing = 0;
    if (mode == NET_REPLAY && !autoplay && r)
    {
        WaitForHost(&spawnsLen, spawnPos, 20000, "spawn");
        if (spawnPos < spawnsLen) { r[0] = spawnZ[spawnPos]; r[1] = spawnW[spawnPos]; spawnPos++; }
        else missing = 1;
    }
    unsigned z = r ? r[0] : 0, w = r ? r[1] : 0;
    ULONG_PTR result = real(a, b, c, d, e, f, g, h);
    if (mode != NET_OFF)
    {
        if (missing) NetLog("# DIFF: spawn %d not in the record (its RNG not set)", spawnPos + 1);
        NetLog("spawn r=%08x:%08x f=%u", z, w, frame); RngMark();
    }
    return result;
}

static ULONG_PTR HookSpawnReinf(void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h)
{
    return SpawnHook(realSpawnReinf, a, b, c, d, e, f, g, h);
}

static ULONG_PTR HookSpawnEntrance(void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h)
{
    return SpawnHook(realSpawnEntrance, a, b, c, d, e, f, g, h);
}

static void *HookSceneCreate(void *scene, void *a2, void *a3, void *a4)
{
    unsigned *r = Rng();
    int inside = 0;   /* guest: joined inside the host's battle */
    UiForget();
    int joining = 0;  /* guest: this scene is the join of the host's battle from its save */
    int mapRejoinScene = 0;   /* guest: this scene is loaded from a save of the host's map (a map rejoin) */
    soloScene = 0;
    interiorSince = 0;
    combatScript[0] = 0;
    crewCommands = 0;
    if (me == 1) SwapSet(0, "a new scene");   /* the mission Lua's answer for this mission is read again (SwapRead) */
    /* Host: a new scene after a battle not won (lost, then Restart Mission; retreat): that makes no save of its own,
     * the guest joins from the first one written once the new battle runs (as after a checkpoint load). */
    if (hosting && combatScene == 1 && !NetLogHasFrom("\nwon\r\n", sceneLogAt))
    {
        saveAfterCheckpoint = 1;
        NetLog("# host: a new scene after a battle not won: a save once the next battle runs (the guest joins from it)");
    }
    combatScene = -1;   /* the mission script (if it is a combat mission) writes the file again */
    DeleteFileW(combatPath);
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        sceneLogAt = outPath[0] && GetFileAttributesExW(outPath, GetFileExInfoStandard, &fa) ? ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow : 0;
    }
    lastPts = NULL;     /* the old scene's PlayerTurnSimulator */
    memset(slots, 0, sizeof slots);   /* and its portrait slots */
    skipUi = NULL;      /* and its HUD */
    /* and its trace system: found once per game until 2.12.0, so after a rejoin / the next mission the other player's
     * sight line was made with the old world's (faults at 0x124add / 0x28f8cd, then off after 12: laptop test 12, "the
     * aim line sometimes doesn't show") */
    traceSystem = aimUi = NULL;
    memset(aims, 0, sizeof aims);
    aimTraceFaults = aimTraceOff = 0;
    memset(&ownAim, 0, sizeof ownAim);   /* its PTS is gone with the scene */
    ConvReset();
    camDefer.want = camDefer.due = 0;
    skipPending = 0;
    if (mapJoinPending && live && InteriorSceneStart()) mapJoinPending = 0;   /* the solo-scene path below takes it */
    else if (mapJoinPending && live)
    {
        /* The host's mission from the map, started here by its "mapmission" line: the replay starts at that line. */
        mapJoinPending = 0;
        if (NetTcpRebase(mapJoinFrom))
        {
            ResetForJoin(mapJoinEnds);
            joinedMid = 0;
            mapJoin = 1;
            MapJoinRebased();
            NetLog("# entering the host's mission from the map (host log byte %lld)", mapJoinFrom);
        }
        else NetLog("# ERROR: the replay file doesn't reach back to host log byte %lld: the mission from the map not joined", mapJoinFrom);
    }
    if (rejoinPending && live)
    {
        /* The battle of the host's save written at the main menu: the replay starts over at that point of the log. */
        rejoinPending = 0;
        leftMid = 0;
        if (NetTcpRebase(rejoinFrom))
        {
            ResetForJoin(rejoinEnds);
            if (rejoinBattle)
            {
                joining = 1;
                NetTcpSend("rejoin");
                NetLog("# joining the host's battle from its save (host log byte %lld)", rejoinFrom);
            }
            else
            {
                /* A save of the host's map: this scene is the save's map / bar / submarine, not a mission (it was taken
                 * for a join inside the host's mission: actor table asked for, 2026-12-07). */
                joinedMid = 0;
                mapRejoinScene = 1;
                NetLog("# back to the host's map from its save (host log byte %lld)", rejoinFrom);
                rejoinAskedAt = 0;
                hostMenuWait = 0;
            }
        }
        else NetLog("# ERROR: the replay file doesn't reach back to host log byte %lld: not joined", rejoinFrom);
    }
    if (mode == NET_REPLAY && !autoplay && r)
    {
        /* Loaded from the host's save inside its mission: the host doesn't load a scene, so no line is coming. */
        /* Only the join itself (a later scene of a guest that joined inside: the world map, its bar — they were taken
         * for joins again: "joined inside the host's mission" on the map). */
        if (joinedMid && scenePos == 0 && (joining || !scenesMade))
        {
            ULONGLONG until = GetTickCount64() + 2000;   /* a short look (not a DIFF when nothing comes) */
            while (scenesLen == 0 && GetTickCount64() < until) { ReadMore(); if (scenesLen == 0) Sleep(20); }
            /* Only the scene lines right at the save's byte (nothing played before them) are this battle's — the host
             * makes two in a row entering a mission from the map: the last one is the mission's. A scene line after
             * entries is a later scene of the host: it restarted the mission while this game loaded the older save
             * (2026-11-29, laptop test 11: the guest took the restart's scene for its own and stood in the old battle;
             * joined at the restart, it took the 2nd of the pair for "the host went on" and quit at once). */
            int atStart = 0;
            while (atStart < scenesLen && sceneAt[atStart] == 0) atStart++;
            if (atStart == 0) scenePos = -1;
            else
            {
                if (atStart > 1) NetLog("# joined at the host's mission start: %d scene lines there, the last one is this battle's", atStart);
                scenePos = atStart - 1;
            }
            if (scenesLen > atStart) NetLog("# the host made %d scene(s) after this save: it went on (restart / next scene) while this game loaded", scenesLen - atStart);
        }
        /* Only the first scene of the game waits for the host's: later ones are the world map (it is a scene too: a
         * guest back on the map hung on a black screen until the host made one) or battles joined from the host's
         * save (joinedMid, above). A loader join from a map save: its first scene is that save's map / bar / submarine,
         * never a host mission (those come by "mapmission" = mapJoin). The fresh map save starts the replay after the
         * host's last scene line, so waiting here hung the loading screen until the host loaded another scene. */
        else if ((scenesMade || loaderSave || mapRejoinScene) && !mapJoin)
        {
            NetLog("# a scene of this game alone (the world map, a bar, the submarine): not the host's, the netplay stands aside");
            /* Out of the menu (the player's Continue after the 90 s wait): a left-over rejoinAskedAt ignored the host's
             * next "hostmenu" and the map digest's resync (2026-12-07). */
            if (rejoinAskedAt) NetLog("# the rejoin wait ends: this game is out of the main menu");
            rejoinAskedAt = 0;
            hostMenuWait = 0;
            soloScene = 1;
            scenesMade++;
            InteriorRejoinStart(loaderSave || mapRejoinScene);
            return realSceneCreate(scene, a2, a3, a4);
        }
        else WaitForHost(&scenesLen, scenePos, mapJoin ? 30000 : 180000, "mission scene");
        if (scenePos == -1) { scenePos = 0; inside = 1; NetLog("# joined inside the host's mission: no scene line, RNG from the commands"); }
        else if (scenePos < scenesLen) { r[0] = sceneZ[scenePos]; r[1] = sceneW[scenePos]; scenePos++; }
        else NetLog("# DIFF: mission scene %d not in the record (its RNG not set)", scenePos + 1);
    }
    if (mode != NET_OFF && r) { NetLog("scene r=%08x:%08x", r[0], r[1]); RngMark(); }
    /* World steps count from the scene, as the host's do; joined inside the host's battle: from its first step read. */
    worldSteps = kLogged = worldClock = 0;
    holdFrames = 0;
    MotionReset();
    releasedCap = -1;
    stepsAligned = !inside;
    /* A new mission: the host waits for the guest again (not for one that left), the guest says "ready" again from it. */
    if (hosting && guestIn) { guestIn = 0; NetLog(guestAway ? "# new mission: the guest is away, not waited for" : "# new mission: waiting for the guest to enter the battle"); }
    readySentFor = 0;
    userLeft = 0;
    hostWon = -1;
    wonTold = 0;
    DeleteFileW(wonPath);
    remoteMove.id = -1; remoteMove.want = remoteMove.shown = 0;
    DeleteFileW(movePath);
    destsLen = 0;
    scenesMade++;
    if (hosting && saveAfterCheckpoint == 1) { saveAfterCheckpoint = 2; checkpointSceneAt = GetTickCount64(); }
    return realSceneCreate(scene, a2, a3, a4);
}

static ULONG_PTR HookPopupShow(void *sim, void *name, ULONG_PTR flag, float f)
{
    popupTick = GetTickCount64();
    return realPopupShow(sim, name, flag, f);
}

unsigned long long NetPopupTick(void) { return popupTick; }

static int FromHex(const char *s, unsigned char *out, int max)
{
    int n = 0;
    while (s[0] && s[1] && s[0] != ' ')
    {
        if (n >= max) return -1;
        unsigned v;
        if (sscanf(s, "%2x", &v) != 1) return -1;
        out[n++] = (unsigned char)v;
        s += 2;
    }
    return n;
}

/* Parses one log line into e. Returns the origin (ORIGIN_*) or -1 for lines that are not commands/turn ends.
 * Fields added later (r= on turn ends, e=, d=) are optional, so older records still replay. */
int NetParseLine(const char *line, void *entry)
{
    Entry *e = (Entry *)entry;
    char origin[16];
    unsigned s;
    memset(e, 0, sizeof *e);
    e->ent = e->ao = e->to = -1;
    e->step = -1;
    if (sscanf(line, "end %u o=%15s", &s, origin) == 2)
    {
        const char *r = strstr(line, " r=");
        if (r && sscanf(r + 3, "%x:%x", &e->z, &e->w) != 2) return -1;
        const char *fa = strstr(line, " fa=");   /* the faction whose turn it ended */
        if (fa) sscanf(fa + 4, "%31s", e->name);
        e->kind = 'e';
    }
    else
    {
        if (sscanf(line, "cmd %u o=%15s", &s, origin) != 2) return -1;
        const char *a = strstr(line, " a="), *i = strstr(line, " i="), *n = strstr(line, " n="), *t = strstr(line, " t="),
                   *fl = strstr(line, " fl="), *r = strstr(line, " r="), *d = strstr(line, " d="), *ao = strstr(line, " ao="),
                   *to = strstr(line, " to=");
        if (!a || !i || !n || !t || !fl || !r) return -1;
        e->actor = atoi(a + 3);
        e->index = atoi(i + 3);
        e->ao = ao ? atoi(ao + 4) : -1;
        e->to = to ? atoi(to + 4) : -1;
        if (sscanf(n + 3, "%63s", e->name) != 1 || sscanf(t + 3, "%d", &e->type) != 1) return -1;
        t = strchr(t, ':');
        if (!t) return -1;
        t++;
        e->dataLen = *t == '?' ? -1 : FromHex(t, e->data, sizeof e->data);
        if (e->dataLen < 0) return -1;
        if (e->type == 4) for (int k = 8 + 12; k < e->dataLen; k += 16) memset(e->data + k, 0, 4);   /* padding, see NetTargetBytes */
        e->flag = atoi(fl + 4);
        if (sscanf(r + 3, "%x:%x", &e->z, &e->w) != 2) return -1;
        if (d) e->depth = atoi(d + 3);
        e->kind = 'c';
    }
    const char *ent = strstr(line, " e="), *fr = strstr(line, " f="), *ws = strstr(line, " w=");
    if (ent) e->ent = atoi(ent + 3);
    if (ws) e->step = _strtoi64(ws + 3, NULL, 10);
    if (fr) e->frame = (unsigned)strtoul(fr + 3, NULL, 10);
    for (int o = 0; o <= ORIGIN_REPLAY; o++)
        if (strcmp(origin, NetOriginName(o)) == 0) return o;
    return ORIGIN_OTHER;
}

size_t NetEntrySize(void) { return sizeof(Entry); }

static int Append(Entry ***list, int *len, const Entry *e)
{
    Entry *copy = (Entry *)malloc(sizeof(Entry));
    Entry **grown = (Entry **)realloc(*list, (*len + 1) * sizeof(Entry *));
    if (!copy || !grown) { free(copy); return 0; }
    *copy = *e;
    *list = grown;
    (*list)[(*len)++] = copy;
    return 1;
}

static wchar_t hostInfo[160];   /* live: "host:port" for the log */

static int statesRecorded, scriptCap, aiCommands;

static void ParseScriptLine(const char *line)
{
    static Entry tmp;
    if (strncmp(line, "state ", 6) == 0) { statesRecorded++; return; }
    if (strncmp(line, "await guest", 11) == 0) { awaitsArrived++; return; }
    if (strncmp(line, "mapsnap ", 8) == 0) return;   /* world map follow (18_map_follow.c reads these itself) */
    if (strncmp(line, "ords", 4) == 0 && (line[4] == ' ' || line[4] == 0))
    {
        if (!joinedMid || ordSeedLen >= 0) return;   /* only the first one, and only for a guest joining inside */
        ordSeedLen = 0;
        for (const char *p = line + 4; *p && ordSeedLen < MAX_ACTORS;)
        {
            char *end;
            long v = strtol(p, &end, 10);
            if (end == p) break;
            ordSeed[ordSeedLen++] = (int)v;
            p = end;
        }
        return;
    }
    if (strncmp(line, "name host ", 10) == 0 || strncmp(line, "name guest ", 11) == 0)
    {
        char n[64];
        int isHost = line[5] == 'h';
        strncpy(n, line + (isHost ? 10 : 11), 63);
        n[63] = 0;
        n[strcspn(n, "\r\n")] = 0;
        SetName(isHost ? hostName : guestName, n);
        if (isHost && guestSlotPath[0]) WriteCoopSlot();   /* the main menu marks the co-op slot with this nick */
        return;
    }
    unsigned z, w;
    if (sscanf(line, "spawn r=%x:%x", &z, &w) == 2)
    {
        if (spawnsLen < 256) { spawnZ[spawnsLen] = z; spawnW[spawnsLen] = w; spawnsLen++; }
        return;
    }
    int sw;
    if (sscanf(line, "swap %d", &sw) == 1)
    {
        if (me == 2 && (sw != 0) != (ownerSwap != 0)) { SwapSet(sw != 0, "the host's choice"); if (sw) Notify("solo_you", 0); }
        return;
    }
    if (strncmp(line, "crewsig ", 8) == 0) { if (me == 2 && live) CrewSigFromLine(line + 8); return; }
    if (strncmp(line, "owners ", 7) == 0)
    {
        if (me == 2) OwnersParse(line + 7);
        return;
    }
    if (sscanf(line, "scene r=%x:%x", &z, &w) == 2)
    {
        if (me == 2) SwapSet(0, "the host's next scene");
        if (scenesLen < 16) { sceneZ[scenesLen] = z; sceneW[scenesLen] = w; sceneAt[scenesLen] = scriptLen; sceneCheckpoint[scenesLen] = checkpointLine; sceneByte[scenesLen] = NetTcpBase() + scriptOffset; scenesLen++; }
        checkpointLine = 0;
        return;
    }
    if (strncmp(line, "checkpoint", 10) == 0 && (line[10] == '\n' || line[10] == '\r' || !line[10]))
    {
        checkpointLine = NetTcpBase() + scriptOffset;
        return;
    }
    int refusedAo;
    char why[16];
    if (sscanf(line, "refused ao=%d %15s", &refusedAo, why) == 2)
    {
        /* The host didn't play our command: stop waiting for it, say why over the crewmate. */
        if (pending > 0) pending--;
        char name[32];
        sprintf(name, "refused_%s", why);
        if (strcmp(why, "chain") != 0) Notify(name, IdOfOrdinal(refusedAo, -1));   /* the rest of a refused frame: said already */
        return;
    }
    if (line[0] == 'k' && line[1] == ' ')
    {
        hostSteps = _strtoi64(line + 2, NULL, 10);   /* the host's world step (only a hosting game writes these) */
        if (hostStepsFirst < 0) hostStepsFirst = hostSteps;
        return;
    }
    if (strncmp(line, "aim ", 4) == 0)
    {
        if (live) AimFromLine(line + 4);   /* the host's aim (a file replay: ignored) */
        return;
    }
    if (strncmp(line, "move ", 5) == 0)
    {
        if (live) MoveFromLine(line + 5);   /* the host's move target */
        return;
    }
    if (strncmp(line, "ap ", 3) == 0)
    {
        int pao, pv;   /* the host's crewmate's action points: set after what came before (ApWatch) */
        if (live && apPendLen < 32 && sscanf(line + 3, "ao=%d v=%d", &pao, &pv) == 2)
        {
            apPend[apPendLen].ao = pao; apPend[apPendLen].v = pv; apPend[apPendLen].at = scriptLen;
            RcOf(line, apPend[apPendLen].rc, sizeof apPend[apPendLen].rc);
            apPendLen++;
        }
        return;
    }
    if (strncmp(line, "conv ", 5) == 0) { if (live) ConvFromLine(line + 5); return; }   /* the host's dialogue line (ConvWatch) */
    if (strncmp(line, "convbase ", 9) == 0) { if (live) ConvBase(atoi(line + 9)); return; }
    if (strcmp(line, "skipcut") == 0)
    {
        /* The host skipped its cutscene: ours too, once the replay is there (SkipApply). */
        if (live) { skipPending = 1; skipPendingAt = scriptLen; skipReachedAt = 0; }
        return;
    }
    if (strncmp(line, "hostleft", 8) == 0)
    {
        /* The host quit its battle to the main menu: this battle is over too (HookSimUpdate goes to the menu). */
        hostLeftAt = GetTickCount64();
        return;
    }
    if (strncmp(line, "won", 3) == 0 && (!line[3] || line[3] == '\r' || line[3] == '\n'))
    {
        /* The host's battle is won (its mission Lua, OnMissionVictory): this one is won too once it has played what
         * came before (FollowVictory) — a guest whose own mission script didn't end it went into an enemy turn no one
         * plays and froze there (2026-11-28, laptop test 5). */
        if (hostWon < 0) { hostWon = scriptLen; hostWonAt = GetTickCount64(); }
        return;
    }
    int o = NetParseLine(line, &tmp);
    if (o >= 0 && tmp.step >= 0 && o != ORIGIN_PREVIEW)
    {
        hostSteps = tmp.step;
        if (hostStepsFirst < 0) hostStepsFirst = tmp.step;
    }
    if (o >= 0 && tmp.kind == 'e') endsArrived++;
    if (o >= 0 && tmp.kind == 'c' && pending && strstr(line, " by=guest"))   /* ours, back from the host */
    {
        pending--;
        if (pendingSentAt)
        {
            ULONGLONG ms = GetTickCount64() - pendingSentAt;
            stats.rttSum += ms; stats.rttN++;
            if (ms > stats.rttMax) stats.rttMax = ms;
            if (ms > 700) NetLog("# timing: our command came back from the host after %llu ms (slow network or a busy host)", ms);
            pendingSentAt = pending ? GetTickCount64() : 0;
        }
    }
    if (o < 0 || o == ORIGIN_PREVIEW || (tmp.kind == 'c' && tmp.depth > 0)) return;   /* nested = a consequence */
    if (o == ORIGIN_REPLAY) o = ORIGIN_PLAYER;
    if (tmp.kind == 'c' && o == ORIGIN_LUA) luaRecordedLen++;
    /* Autoplay plays the player's decisions only; the guest everything the host decided: the player's and the AI's
     * commands and every turn end. Script commands and consequences follow by themselves. */
    int take = tmp.kind == 'e' ? (o == ORIGIN_PLAYER || guest) : (o == ORIGIN_PLAYER || (guest && o == ORIGIN_AI));
    tmp.origin = o;
    tmp.byGuest = strstr(line, " by=guest") != NULL;
    tmp.statesBefore = statesRecorded;
    tmp.luaBefore = luaRecordedLen;
    tmp.endsBefore = endsRecordedLen;
    if (tmp.kind == 'e' && o != ORIGIN_PLAYER) endsRecordedLen++;
    if (!take) return;
    if (tmp.kind == 'c' && o == ORIGIN_AI) aiCommands++;
    if (scriptLen == scriptCap)
    {
        int cap = scriptCap ? scriptCap * 2 : 64;
        Entry *grown = (Entry *)realloc(script, cap * sizeof(Entry));
        if (!grown) return;
        script = grown;
        scriptCap = cap;
    }
    script[scriptLen++] = tmp;
}

/* Reads the complete lines added to the replay file since the last call (a file replay: all of it at once; live: what
 * the network thread appended meanwhile). */
static void ReadMore(void)
{
    static char line[2 * (MAX_VEC_BYTES + 8) + 512];
    FILE *f = _wfopen(replayPath, L"rb");
    if (!f) return;
    if (_fseeki64(f, scriptOffset, SEEK_SET) == 0)
        while (fgets(line, sizeof line, f))
        {
            size_t n = strlen(line);
            if (n == 0 || line[n - 1] != '\n') break;   /* still being written: next time */
            scriptOffset += (long long)n;
            ParseScriptLine(line);
        }
    fclose(f);
}

static void LoadScript(void)
{
    if (live)
    {
        NetLog("# replay: live from the host %ls, AI off", hostInfo);
        return;
    }
    FILE *f = _wfopen(replayPath, L"r");
    if (!f) { NetLog("# ERROR: no replay file (copy swh2_net_record.log to swh2_net_replay.log)"); mode = NET_RECORD; guest = 0; return; }
    fclose(f);
    ReadMore();
    NetLog("# replay: %d entries (%d ai commands), %d other turn ends, %d scenes, %d spawns%s", scriptLen, aiCommands,
           endsRecordedLen, scenesLen, spawnsLen, guest ? ", AI off" : "");
}

/* Guest: the replay starts over at the rebased replay file, as a guest that joined inside the host's battle. */
static void ResetForJoin(int ends)
{
    scriptLen = scriptPos = 0;
    scriptOffset = 0;
    statesRecorded = aiCommands = 0;
    luaRecordedLen = endsRecordedLen = 0;
    endsSeen = luaSeen = idle = gateWait = 0;
    statesSynced = syncWanted = syncWait = 0;
    gatePassed = clearedFor = 0;
    scenesLen = scenePos = 0;
    checkpointLine = 0;
    spawnsLen = spawnPos = 0;
    earlyEnds = pending = 0;
    endAskedFor = -1;
    endsArrived = ends;
    ordSeedLen = -1;
    ordSeeded = 0;
    ordSim = NULL;
    readySentFor = 0;
    joinedMid = 1;
    hostSteps = hostStepsFirst = -1;
    stepsAligned = 0;
    gaveUp = 0;   /* a fresh start in the host's battle */
    if (rejoinAskedAt) NetLog("# timing: rejoin: back in the host's battle %llu ms after leaving it", GetTickCount64() - rejoinAskedAt);
    if (!joinStartedAt) joinStartedAt = GetTickCount64();
    rejoinAskedAt = 0;
    hostMenuWait = 0;
    DeleteFileW(syncPath);
    DeleteFileW(syncedPath);
}

/* ---- the next battle without a restart (guest) ----
 * Quit to the main menu: the pause menu's "Yes" (0x1c1660) fires the signal at +0x428 of the running level, the battle
 * (GameState+0xc0) or the world map (GameState+0xe8); both connect it to GameState 0xcd030 (fade out, new
 * MainMenuState). GameState::Update 0xc2080 runs every frame in the game ([GameState+0x110]: 0-1 battle, 2-3 map) and
 * fires it when asked (NetQuitToMenu), after its own update, as the button does from the UI.
 * Continue: the profile panel's Continue (0x5f2820) on a slot in use = SetCurrentProfile 0x561d70(slot) + LoadingGame
 * 0x5eebe0(MainMenuState). The game reads its slots once (0x561ae0, no arguments, sets 0xea19c1 = loaded): the main
 * menu's update (MainMenuState vtable 0xbb5588 slot 4, 0x5ee040) writes the host's save into the guest's slot, reads
 * the slots again and presses Continue on it a moment later; its battle rebases the replay (HookSceneCreate).
 * When: while the guest is not in a battle (after its first one), NetIdle fetches the host's save every few seconds;
 * one from a newer battle of the host is kept and the guest goes to the main menu by itself. A guest that left inside
 * the host's battle (pause, Quit; HookQuit) takes the host's latest save of that battle too. */
typedef ULONG_PTR (*GameUpdate_t)(void *game, void *dt);
typedef ULONG_PTR (*Quit_t)(void *game, void *a2, void *a3, void *a4);
typedef ULONG_PTR (*MenuUpdate_t)(void *menu, void *dt);
typedef void (*FireSignal_t)(void *signal);
typedef void (*SetProfile_t)(int slot);
typedef unsigned char (*LoadingGame_t)(void *menu);
typedef void (*LoadSlots_t)(void);
static GameUpdate_t realGameUpdate;
static Quit_t realQuit;
static MenuUpdate_t realMenuUpdate;
#define RVA_GameUpdate 0xc2080
#define RVA_Quit 0xcd030
#define RVA_MenuUpdate 0x5ee040
#define RVA_FireSignal 0xcfb10
#define RVA_SetProfile 0x561d70
#define RVA_LoadingGame 0x5eebe0
#define RVA_LoadSlots 0x561ae0
#define RVA_SlotsLoaded 0xea19c1
static int quitWanted, quitFired;
static ULONGLONG menuSince, continueAt;
static ULONGLONG gameTick;   /* the last GameState update (battle or world map) and its level (+0x110: <= 1 battle, >= 2 map) */
static int gameLevel;

/* ---- checkpoint loads ----
 * The pause menu's / failure popup's "Load checkpoint" = GameState::LoadRestorePoint 0xc7410(GameState): a new GameState
 * in mode 3 (restore point; +0xb0, constructor 0xc1390) loads the battle again from the last in-mission save in memory
 * (0xc64e0), and its scene is made anew. That writes no save, so the guest had nothing to follow (it stopped at the
 * host's new scene line and the host waited for it). Now the host logs "checkpoint" and asks for a save once its battle
 * runs again: GameState::Update saves when [GameState+0xb4] is set and it is safe (0xc2124 -> 0xcc360 -> 0xccc00).
 * The guest, at the scene line after "checkpoint", quits to the main menu and joins from the host's first save written
 * after that line. A guest's own checkpoint load would leave the host's battle: it rejoins the host instead. */
/* Game start that loads a save by itself (loaderSlot): the logo movie (unskippable then: the player's input is
 * blocked until Continue — 2026-11-29, laptop test 10: "the intro plays every time and can't be skipped") is left
 * out, as QuickStart does: LogosSystemState::Update 0x279840 compares the movie count with 1 at 0x279894 (cmp rax, 1). */
#define RVA_LogoCount 0x279894
static void SkipLogoMovie(void)
{
    static const unsigned char cmp1[] = { 0x48,0x83,0xf8,0x01 };
    DWORD rva = ExeRva(RVA_LogoCount);
    unsigned char *at = rva ? (unsigned char *)base + rva : NULL;
    if (!at) return;
    if (memcmp(at, cmp1, 3) == 0 && at[3] == 0) { NetLog("# start: no logo movie (QuickStart)"); return; }
    DWORD old;
    if (memcmp(at, cmp1, 4) != 0 || !VirtualProtect(at + 3, 1, PAGE_EXECUTE_READWRITE, &old)) { NetLog("# ERROR: start: logo movie not skipped (other bytes)"); return; }
    at[3] = 0;
    VirtualProtect(at + 3, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    NetLog("# start: the logo movie skipped (the save loads by itself)");
}

typedef void (*Checkpoint_t)(void *game);
static Checkpoint_t realCheckpoint;
#define RVA_Checkpoint 0xc7410
static int checkpointWanted;
