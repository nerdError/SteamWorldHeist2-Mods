/* World map -> mission together (docs/MULTIPLAYER_MAP.md P3), netplay on. Host: the mission start 0xc97f0 (the only
 * listener of the map scene's signal +0x488, emitted by the loadout's confirm lambda 0x6a52a0) is logged as
 * "mapmission <encounter id> <threat> <immediate> <mission> <encounter string>" before the game queues it. Guest following
 * on its map: on that line it emits the same MissionRequest on its own map scene's signal (0x13bc10; no loadout UI — the
 * crew selection CrewState+0x368 comes with the shared save) and its next scenes take the host's scene lines after that
 * line (mapJoin, HookSceneCreate): no menu trip, no save join, the mission's opening dialogue is seen. */

typedef ULONG_PTR (*MissionStart_t)(void *state, char *req);
typedef void (*SignalEmit_t)(void *signal, void *arg);
#define RVA_MissionStart 0xc97f0   /* IngameSystemState (state, MissionRequest*) */
#define RVA_SignalEmit 0x13bc10    /* (signal, arg*): calls every listener */
#define SCENE_MISSION_SIGNAL 0x488 /* map scene ([[mapSim + 0x340] + 0x10]) */
/* MissionRequest (0x50 bytes is enough): std::string mission definition +0x00, std::string encounter component's
 * string (comp + 0x118) +0x20, int encounter id +0x40, float threat +0x44, byte +0x48 (0 from the loadout = queued
 * transition; else immediate, marks the encounter +0x14b). MSVC std::string: buffer/pointer +0, size +0x10, cap +0x18. */
#define MISSION_STR 128
static MissionStart_t realMissionStart;
static SignalEmit_t signalEmit;
static struct { int want, id; float threat; unsigned char now; char name[MISSION_STR], name2[MISSION_STR]; } mapMission;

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

static ULONG_PTR HookMissionStart(void *state, char *req)
{
    if (me == 1 && mode != NET_OFF)
    {
        char name[MISSION_STR], name2[MISSION_STR];
        int id = 0;
        float threat = 0;
        unsigned char now = 0;
        if (MissionStr(req, name) && MissionStr(req + 0x20, name2) && MapRead(req + 0x40, &id, 4) && MapRead(req + 0x44, &threat, 4) && MapRead(req + 0x48, &now, 1))
            NetLog("mapmission %d %.9g %d %s %s", id, threat, now, name, name2[0] ? name2 : "-");
        else NetLog("# ERROR: mission start: the request can't be read, the guest can't follow from the map");
    }
    return realMissionStart(state, req);
}

/* Guest, FollowRead: hostByte = the host log byte where the line starts (its scene lines come after it). */
static void MissionFromLine(const char *p, long long hostByte)
{
    int now = 0;
    if (me != 2 || sscanf(p, "%d %f %d %127s %127s", &mapMission.id, &mapMission.threat, &now, mapMission.name, mapMission.name2) != 5)
    {
        NetLog("# ERROR: mapmission line not understood: %.120s", p);
        return;
    }
    if (strcmp(mapMission.name2, "-") == 0) mapMission.name2[0] = 0;
    mapMission.now = (unsigned char)now;
    mapMission.want = 1;
    mapJoinFrom = hostByte;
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

/* HookSceneCreate rebased the replay file: FollowRead's offset is from the old one. */
static void MapJoinRebased(void) { followOffset = -1; }

/* Mission crew spawn (TacticsSpawnSimulator 0x400240(sim, dl), from MissionSimulator 0x3a64b0): deploys the first
 * names of CrewState ([[sim+0x10]+0x1aa8]) +0x368 in order into the open placeholders (static RE); logged at entry with
 * the mission sim's vector ([[sim+0x18]+0x368], +0x50 cleared per mission) to find why host and guest deploy others. */
typedef ULONG_PTR (*CrewSpawn_t)(char *sim, ULONG_PTR dl);
#define RVA_CrewSpawn 0x400240
static CrewSpawn_t realCrewSpawn;
static ULONG_PTR HookCrewSpawn(char *sim, ULONG_PTR dl)
{
    char *crew = NULL, *other = NULL;
    MapRead(sim + 0x10, &crew, 8);
    if (crew) MapRead(crew + 0x1aa8, &crew, 8);
    MapRead(sim + 0x18, &other, 8);
    NetLog("# crew spawn (dl %d)", (int)(dl & 0xff));
    if (crew) CrewList("crew spawn pool", crew);
    if (other) CrewList("crew spawn sim+0x18", other);
    return realCrewSpawn(sim, dl);
}

/* EnemyInstall. */
static void MissionInstall(void)
{
    static const unsigned char start[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0xe0, 0xfc, 0xff, 0xff };
    if (ExeRva(RVA_SignalEmit)) signalEmit = (SignalEmit_t)((char *)base + ExeRva(RVA_SignalEmit));
    realMissionStart = (MissionStart_t)InlineHook(RVA_MissionStart, start, sizeof start, (void *)HookMissionStart);
    static const unsigned char spawn[] = { 0x48, 0x8b, 0xc4, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xa8, 0x68, 0xfd, 0xff, 0xff };
    realCrewSpawn = (CrewSpawn_t)InlineHook(RVA_CrewSpawn, spawn, sizeof spawn, (void *)HookCrewSpawn);
    if (probeLog) fprintf(probeLog, "# mission start hook %s, crew spawn hook %s\n", realMissionStart ? "in" : "NOT in", realCrewSpawn ? "in" : "NOT in");
}
