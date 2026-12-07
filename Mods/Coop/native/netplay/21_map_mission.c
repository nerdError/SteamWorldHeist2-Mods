/* World map -> mission together (docs/MULTIPLAYER_MAP.md P3), netplay on. Host: the mission start 0xc97f0 (the only
 * listener of the map scene's signal +0x488, emitted by the loadout's confirm lambda 0x6a52a0) is logged as
 * "mapmission <encounter id> <threat> <immediate> <mission> <encounter string>" before the game queues it. Guest following
 * on its map: on that line it emits the same MissionRequest on its own map scene's signal (0x13bc10; no loadout UI) and
 * its next scenes take the host's scene lines after that line (mapJoin, HookSceneCreate): no menu trip, no save join, the
 * mission's opening dialogue is seen. Crew: the line's last token is the host's selection (see MISSION_CREW). */

typedef ULONG_PTR (*MissionStart_t)(void *state, char *req);
typedef void (*SignalEmit_t)(void *signal, void *arg);
#define RVA_MissionStart 0xc97f0   /* IngameSystemState (state, MissionRequest*) */
#define RVA_SignalEmit 0x13bc10    /* (signal, arg*): calls every listener */
#define SCENE_MISSION_SIGNAL 0x488 /* map scene ([[mapSim + 0x340] + 0x10]) */
/* MissionRequest (0x50 bytes is enough): std::string mission definition +0x00, std::string encounter component's
 * string (comp + 0x118) +0x20, int encounter id +0x40, float threat +0x44, byte +0x48 (0 from the loadout = queued
 * transition; else immediate, marks the encounter +0x14b). MSVC std::string: buffer/pointer +0, size +0x10, cap +0x18. */
#define MISSION_STR 128
/* Crew selection: vector<std::string> of persona names at [state + 0xa0] + 0x5a0 (begin, end +8; 0x20-byte strings). The
 * loadout (writer not found; guess) sets it; 0xc97f0's 0xca280 keeps it across the mission data reset; the deploy 0x402800 reads it as
 * [[sim+0x18]+0x5a0] (empty: fills it from the CrewState roster, entries with +0x50 set skipped) and it stays for the
 * next mission, so a guest without the loadout kept mission 1's pair. Assigned with 0xd53c0 (vector, first, last). */
#define MISSION_DATA 0xa0 /* IngameSystemState: mission data pointer (0xca280: rdi = state + 0xa0) */
#define MISSION_CREW 0x5a0
#define MISSION_CREW_MAX 8
typedef void (*CrewAssign_t)(void *vec, void *first, void *last);
#define RVA_CrewAssign 0xd53c0
static MissionStart_t realMissionStart;
static SignalEmit_t signalEmit;
static CrewAssign_t crewAssign;
static struct
{
    int want, id, crewSet, crewCount;
    float threat;
    unsigned char now;
    char name[MISSION_STR], name2[MISSION_STR], crew[MISSION_CREW_MAX][64];
} mapMission;

static int MissionStr(const char *s, char *out)
{
    size_t n = 0, cap = 0;
    const char *p = s;
    if (!MapRead(s + 0x10, &n, 8) || !MapRead(s + 0x18, &cap, 8) || n >= MISSION_STR) return 0;
    if (cap >= 16 && !MapRead(s, &p, 8)) return 0;
    if (!MapRead(p, out, n)) return 0;
    out[n] = 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)out[i] <= ' ') return 0;   /* one token in the log line */
    return 1;
}

/* std::string of the game's heap (operator new 0xa05748): the game may move the request's strings and free them
 * later (a static buffer here corrupted the heap of both games, stand 2026-11-30). Short ones in place (SSO). */
static int MissionStrSet(char *s, const char *text)
{
    size_t n = strlen(text);
    memset(s, 0, 0x20);
    *(size_t *)(s + 0x10) = n;
    if (n < 16) { memcpy(s, text, n + 1); *(size_t *)(s + 0x18) = 15; return 1; }
    DWORD newRva = ExeRva(RVA_OpNew);
    char *buf = newRva ? (char *)((OpNew_t)(base + newRva))(n + 1) : NULL;
    if (!buf) return 0;
    memcpy(buf, text, n + 1);
    *(char **)s = buf;
    *(size_t *)(s + 0x18) = n;
    return 1;
}

/* The crew selection of the mission data [owner] as "a,b,c" ("-" when empty: the deploy fills it from the roster). */
static int MissionCrewText(void *owner, char *out, int cap)
{
    char *data = NULL, *at = NULL, *end = NULL, name[MISSION_STR];
    int k = 0;
    if (!MapRead(owner, &data, 8) || !data || !MapRead(data + MISSION_CREW, &at, 8) || !MapRead(data + MISSION_CREW + 8, &end, 8)) return 0;
    if (end < at || end - at > MISSION_CREW_MAX * 0x20) return 0;
    for (; at < end; at += 0x20)
    {
        if (!MissionStr(at, name) || strchr(name, ',') || strlen(name) >= 64) return 0;
        k += _snprintf(out + k, cap - k, "%s%s", k ? "," : "", name);
        if (k < 0 || k >= cap) return 0;
    }
    if (!k) strcpy(out, "-");
    return 1;
}

/* Guest: the host's selection into its own mission data before 0xc97f0 runs. The source strings point at mapMission
 * (heap form, cap 63, even for short names): 0xd53c0 only copies from them. */
static void MissionCrewSet(void *state)
{
    static char src[MISSION_CREW_MAX][0x20];
    char *data = NULL, line[MISSION_STR];
    if (!crewAssign || !MapRead((char *)state + MISSION_DATA, &data, 8) || !data) { NetLog("# ERROR: mission crew: no mission data here, the deployed crew may differ"); return; }
    for (int i = 0; i < mapMission.crewCount; i++)
    {
        memset(src[i], 0, 0x20);
        *(char **)src[i] = mapMission.crew[i];
        *(size_t *)(src[i] + 0x10) = strlen(mapMission.crew[i]);
        *(size_t *)(src[i] + 0x18) = 63;
    }
    crewAssign(data + MISSION_CREW, src, src[mapMission.crewCount]);
    NetLog("# mission crew set to the host's: %s", MissionCrewText((char *)state + MISSION_DATA, line, sizeof line) ? line : "(unreadable)");
}

static ULONG_PTR HookMissionStart(void *state, char *req)
{
    if (me == 1 && mode != NET_OFF)
    {
        char name[MISSION_STR], name2[MISSION_STR], crew[MISSION_STR];
        int id = 0;
        float threat = 0;
        unsigned char now = 0;
        if (MissionStr(req, name) && MissionStr(req + 0x20, name2) && MapRead(req + 0x40, &id, 4) && MapRead(req + 0x44, &threat, 4) && MapRead(req + 0x48, &now, 1))
        {
            if (!MissionCrewText((char *)state + MISSION_DATA, crew, sizeof crew)) { NetLog("# ERROR: mission start: crew selection unreadable, the guest keeps its own"); strcpy(crew, "?"); }
            NetLog("mapmission %d %.9g %d %s %s %s %d", id, threat, now, name, name2[0] ? name2 : "-", crew, endsLogged);
        }
        else NetLog("# ERROR: mission start: the request can't be read, the guest can't follow from the map");
    }
    else if (me == 2 && mapMission.crewSet)
    {
        mapMission.crewSet = 0;
        MissionCrewSet(state);
    }
    return realMissionStart(state, req);
}

/* Guest, FollowRead: hostByte = the host log byte where the line starts (its scene lines come after it). */
static void MissionFromLine(const char *p, long long hostByte)
{
    int now = 0;
    char crew[MISSION_STR] = "?";
    int ends = 0;   /* last field: the host's turn-end count at this line (its turn numbers are cumulative over the game) */
    if (me != 2 || sscanf(p, "%d %f %d %127s %127s %127s %d", &mapMission.id, &mapMission.threat, &now, mapMission.name, mapMission.name2, crew, &ends) < 5)
    {
        NetLog("# ERROR: mapmission line not understood: %.120s", p);
        return;
    }
    if (strcmp(mapMission.name2, "-") == 0) mapMission.name2[0] = 0;
    /* Interiors (bar / shop / roaming scene, entity template WM_ROAMING; names end _bar, _shop, _roaming_NN): each game
     * has its own (docs/MULTIPLAYER_MAP.md P6 not built). Following the host in made the host's exit look like "left its
     * battle" -> the guest quit to the main menu (2026-12-06 play test). The guest waits on the map. */
    const char *tail = strrchr(mapMission.name, '_');
    if (tail && (strcmp(tail, "_bar") == 0 || strcmp(tail, "_shop") == 0 || strstr(mapMission.name, "_roaming_")))
    {
        NetLog("# the host enters %s (an interior): not followed, this game stays on the map", mapMission.name);
        return;
    }
    /* "?" = the host couldn't read it: keep ours. "-" = empty: both fill it from the shared roster. */
    mapMission.crewCount = 0;
    mapMission.crewSet = strcmp(crew, "?") != 0;
    if (mapMission.crewSet && strcmp(crew, "-") != 0)
        for (char *tok = strtok(crew, ","); tok && mapMission.crewCount < MISSION_CREW_MAX; tok = strtok(NULL, ","))
            strncpy(mapMission.crew[mapMission.crewCount++], tok, 63);
    mapMission.now = (unsigned char)now;
    mapMission.want = 1;
    mapJoinFrom = hostByte;
    mapJoinEnds = ends;
}

static ULONGLONG mapJoinAt;

/* Emits mapMission as the loadout's confirm does (all listeners: 0xc97f0). */
static void MissionEmit(char *scene, int id)
{
    static char req[0x60];
    memset(req, 0, sizeof req);
    if (!MissionStrSet(req, mapMission.name) || !MissionStrSet(req + 0x20, mapMission.name2)) { NetLog("# ERROR: mission start: no memory for the request"); return; }
    *(int *)(req + 0x40) = id;
    *(float *)(req + 0x44) = mapMission.threat;
    req[0x48] = (char)mapMission.now;
    signalEmit(scene + SCENE_MISSION_SIGNAL, req);
}

static char *MissionScene(char *mapSim)
{
    char *encSim = NULL, *scene = NULL;
    if (!MapRead(mapSim + 0x340, &encSim, 8) || !encSim || !MapRead(encSim + 0x10, &scene, 8)) return NULL;
    return scene;
}

/* Guest, every map frame before the update (after FollowRead). */
static void MissionTick(char *mapSim)
{
    /* Still on the map long after the start (the game refused it: another transition running): back to save joins. */
    if (mapJoinPending && GetTickCount64() - mapJoinAt > 60000) { mapJoinPending = 0; NetLog("# ERROR: the host's mission %s didn't start here within 60 s", mapMission.name); }
    if (!mapMission.want) return;
    mapMission.want = 0;
    char *scene = MissionScene(mapSim);
    if (!signalEmit || !scene)
    {
        NetLog("# ERROR: the host's mission %s from the map: no map scene here, not started", mapMission.name);
        return;
    }
    EnemySlot *e = EnemySlotOf(mapMission.id, 0);
    int id = e && e->local ? e->local - 1 : mapMission.id;
    mapJoinPending = 1;
    mapJoinAt = GetTickCount64();
    NetLog("# the host starts mission %s from the map (encounter %d, here %d, threat %g): starting it here", mapMission.name, mapMission.id, id, mapMission.threat);
    MissionEmit(scene, id);
}

/* Stand self-test (host, probe file line "mission <name>"): 45 s on the map (after SpawnSelfTest) it starts that
 * mission as if the loadout confirmed it (encounter id 0, threat 1); on each map visit, 3 times per game. */
static void MissionSelfTest(char *mapSim, ULONGLONG now)
{
    static int count;
    static ULONGLONG startedFor;
    char *scene;
    if (count >= 3 || startedFor == mapSince || !probeMission[0] || me != 1 || now - mapSince < 45000 || !signalEmit || !(scene = MissionScene(mapSim))) return;
    count++;
    startedFor = mapSince;
    memset(&mapMission, 0, sizeof mapMission);
    strcpy(mapMission.name, probeMission);
    mapMission.threat = 1;
    fprintf(probeLog, "%llu mission self-test: starting %s\n", now - probeStart, probeMission);
    MissionEmit(scene, 0);
}

/* HookSceneCreate rebased the replay file at the "mapmission" line: FollowRead's offset is from the old one (-2: see FollowRead). */
static void MapJoinRebased(void) { followOffset = -2; }

/* Mission crew deploy (TacticsSpawnSimulator 0x402800(sim, spawn group def), from MissionSimulator 0x3a64b0): logs
 * the selection it deploys ([[sim+0x18]+0x5a0], "-" = filled from the roster now); host and guest lines must match. */
typedef ULONG_PTR (*CrewSpawn_t)(char *sim, void *def);
#define RVA_CrewSpawn 0x402800
static CrewSpawn_t realCrewSpawn;
static ULONG_PTR HookCrewSpawn(char *sim, void *def)
{
    char line[MISSION_STR];
    NetLog("# crew deploy: %s", MissionCrewText(sim + 0x18, line, sizeof line) ? line : "(unreadable)");
    return realCrewSpawn(sim, def);
}

/* EnemyInstall. */
static void MissionInstall(void)
{
    static const unsigned char start[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0xe0, 0xfc, 0xff, 0xff };
    if (ExeRva(RVA_SignalEmit)) signalEmit = (SignalEmit_t)((char *)base + ExeRva(RVA_SignalEmit));
    if (ExeRva(RVA_CrewAssign)) crewAssign = (CrewAssign_t)((char *)base + ExeRva(RVA_CrewAssign));
    realMissionStart = (MissionStart_t)InlineHook(RVA_MissionStart, start, sizeof start, (void *)HookMissionStart);
    static const unsigned char spawn[] = { 0x48, 0x8b, 0xc4, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
    realCrewSpawn = (CrewSpawn_t)InlineHook(RVA_CrewSpawn, spawn, sizeof spawn, (void *)HookCrewSpawn);
    if (probeLog) fprintf(probeLog, "# mission start hook %s, crew spawn hook %s\n", realMissionStart ? "in" : "NOT in", realCrewSpawn ? "in" : "NOT in");
}
